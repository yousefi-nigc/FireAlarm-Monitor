/*
 * net_if.h on the FAM-GW board: W5500 + WIZnet ioLibrary_Driver
 * (https://github.com/Wiznet/ioLibrary_Driver):
 *   Ethernet/  wizchip_conf, socket, W5500     (set _WIZCHIP_ to W5500)
 *   Internet/DHCP/  DHCP client
 *   Internet/MQTT/  Paho embedded MQTT client + mqtt_interface
 * Time is synchronised with a minimal SNTP request on a UDP socket.
 *
 * Sockets: 0 = DHCP, 1 = MQTT, 2 = SNTP, 3 = HTTP (web page).
 */
#include <string.h>
#include "main.h"
#include "net_if.h"
#include "board_io.h"
#include "wizchip_conf.h"
#include "socket.h"
#include "dhcp.h"
#include "MQTTClient.h"
#include "mqtt_interface.h"
#include "http_w5500.h"
#include "net_w5500_hw.h"
#include "tls_w5500.h"
#include "app_config.h"
#include "bio_diag.h"

#define SOCK_DHCP            0
#define SOCK_MQTT            1
#define SOCK_SNTP            2
#define SNTP_LOCAL_PORT      12300u
#define NTP_UNIX_OFFSET      2208988800ull   /* seconds 1900 -> 1970 */
#define RECONNECT_MS         5000u
#define LINK_CHECK_MS        500u
#define SNTP_RETRY_MS        60000u
#define SNTP_RESYNC_MS       (6u * 3600u * 1000u)
#define SNTP_RESYNC_LSI_MS   (15u * 60u * 1000u)   /* RTC on LSI (no crystal) drifts more */
#define MQTT_CMD_TIMEOUT_MS  1000u

extern SPI_HandleTypeDef hspi1;

#define W5500_VERSION        0x04u
#define W5500_RTR_MARK       2001u   /* our retry time (x100 us); the reset default is 2000 */
#define HW_RETRY_MS          5000u

static const net_config_t *s_cfg;
static uint8_t       s_mac[6];
static bool          s_hw_ok;           /* W5500 answered with the right version */
static bool          s_hw_reported;     /* "not found" logged once, not every retry */
static uint32_t      s_t_hw;
static wiz_NetInfo   s_info;
static net_state_t   s_state = NET_DOWN;
static bool          s_link, s_ip_ok;
static uint32_t      s_t_link, s_t_retry, s_t_sntp;
static uint16_t      s_dhcp_ms;          /* 1 ms tick -> DHCP 1 s tick */
static bool          s_time_ok;
static uint8_t       s_dhcp_buf[548];
static Network       s_net;
static MQTTClient    s_mqtt;
static unsigned char s_tx[512], s_rx[1400];   /* rx holds a 1 KB firmware chunk + header */
static net_rx_cb_t   s_rx_cb;

/* Incoming messages are copied here and handed to the application only after
 * MQTTYield() returns. Handling them inside the MQTT library is not safe:
 * the library then sends the PUBACK with the 1 ms yield timer, which has
 * expired if the handler took longer (a flash write, a publish), and the
 * session is dropped. A publish from inside the handler would also re-enter
 * the library while it still uses its receive buffer. */
#define RXQ_SLOTS 3u
static struct {
    uint16_t tlen, plen;
    char     data[sizeof s_rx];
} s_rxq[RXQ_SLOTS];
static uint8_t  s_rxq_head, s_rxq_count;
static uint32_t s_rxq_dropped;
static void deliver_queued(void);

/* ------------------------------------------------- W5500 SPI callbacks */

static void cs_sel(void)   { HAL_GPIO_WritePin(W5500_CS_GPIO_Port, W5500_CS_Pin, GPIO_PIN_RESET); }
static void cs_desel(void) { HAL_GPIO_WritePin(W5500_CS_GPIO_Port, W5500_CS_Pin, GPIO_PIN_SET); }

static uint8_t spi_rb(void)
{
    uint8_t tx = 0xFF, rx = 0;
    HAL_SPI_TransmitReceive(&hspi1, &tx, &rx, 1, 10);
    return rx;
}

static void spi_wb(uint8_t b) { HAL_SPI_Transmit(&hspi1, &b, 1, 10); }
static void spi_rbuf(uint8_t *p, uint16_t n) { HAL_SPI_Receive(&hspi1, p, n, 50); }
static void spi_wbuf(uint8_t *p, uint16_t n) { HAL_SPI_Transmit(&hspi1, p, n, 50); }

/* ------------------------------------------------------------- MQTT */

static void mqtt_close(void)
{
    if (s_mqtt.isconnected) {
        MQTTDisconnect(&s_mqtt);
    }
    s_mqtt.isconnected = 0;
    tls_stop();
    close(SOCK_MQTT);
}

static void mqtt_try_connect(void)
{
    MQTTPacket_connectData opt = MQTTPacket_connectData_initializer;

#if APP_TEST_ROLLBACK
    {
        static bool said;
        if (!said) bio_log("TEST BUILD (APP_TEST_ROLLBACK): not connecting to the server\r\n");
        said = true;
        return;
    }
#endif

    NewNetwork(&s_net, SOCK_MQTT);
    diag_stage(DIAG_NET_TCP_CONNECT);
    if (ConnectNetwork(&s_net, (uint8_t *)s_cfg->server_ip, s_cfg->server_port) != SOCK_OK) {
        close(SOCK_MQTT);
        bio_log("server %u.%u.%u.%u unreachable\r\n", s_cfg->server_ip[0],
                s_cfg->server_ip[1], s_cfg->server_ip[2], s_cfg->server_ip[3]);
        return;
    }
    diag_stage(DIAG_NET_TLS);
    if (s_cfg->use_tls && !tls_start(&s_net, APP_TLS_HOSTNAME)) {
        disconnect(SOCK_MQTT);
        close(SOCK_MQTT);
        return;                                  /* reason already logged */
    }
    MQTTClientInit(&s_mqtt, &s_net, MQTT_CMD_TIMEOUT_MS, s_tx, sizeof s_tx, s_rx, sizeof s_rx);
    opt.MQTTVersion = 4;
    opt.clientID.cstring = (char *)s_cfg->client_id;
    opt.username.cstring = (char *)s_cfg->token;
    opt.keepAliveInterval = 60;
    opt.cleansession = 1;
    diag_stage(DIAG_NET_MQTT_CONNECT);
    if (MQTTConnect(&s_mqtt, &opt) != SUCCESS) {
        bio_log("MQTT connect refused (check token)\r\n");
        mqtt_close();
    }
}

/* ------------------------------------------------------------- SNTP */

static void sntp_request(void)
{
    uint8_t pkt[48];

    memset(pkt, 0, sizeof pkt);
    pkt[0] = 0x1B;                       /* LI = 0, version 3, mode 3 (client) */
    close(SOCK_SNTP);
    if (socket(SOCK_SNTP, Sn_MR_UDP, SNTP_LOCAL_PORT, 0) == SOCK_SNTP) {
        sendto(SOCK_SNTP, pkt, sizeof pkt, (uint8_t *)s_cfg->ntp_ip, 123);
    }
}

static void sntp_poll(void)
{
    uint8_t pkt[56], ip[4];
    uint16_t port;
    int32_t n;

    if (getSn_SR(SOCK_SNTP) != SOCK_UDP || getSn_RX_RSR(SOCK_SNTP) == 0u) {
        return;
    }
    n = recvfrom(SOCK_SNTP, pkt, sizeof pkt, ip, &port);
    if (n >= 48) {
        /* transmit timestamp: seconds at byte 40, fraction at byte 44 */
        uint64_t sec  = ((uint64_t)pkt[40] << 24) | ((uint32_t)pkt[41] << 16) | ((uint32_t)pkt[42] << 8) | pkt[43];
        uint64_t frac = ((uint64_t)pkt[44] << 24) | ((uint32_t)pkt[45] << 16) | ((uint32_t)pkt[46] << 8) | pkt[47];
        if (sec > NTP_UNIX_OFFSET) {
            bio_set_unix_ms((sec - NTP_UNIX_OFFSET) * 1000u + ((frac * 1000u) >> 32));
            s_time_ok = true;
            bio_log("time synchronised\r\n");
        }
    }
    close(SOCK_SNTP);
}

/* ---------------------------------------------------------- public API */

/* STM32F4DISCOVERY: the on-board accelerometer shares SPI1 (PA5-PA7) and is
 * selected by PE3 (low = SPI). Keep it deselected so it can never answer in
 * place of the W5500. PE3 is not used on the FAM-GW board. */
static void disco_accel_off(void)
{
    GPIO_InitTypeDef g = {0};

    __HAL_RCC_GPIOE_CLK_ENABLE();
    HAL_GPIO_WritePin(GPIOE, GPIO_PIN_3, GPIO_PIN_SET);
    g.Pin = GPIO_PIN_3;
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOE, &g);
}

/* SPI1 clock choices (APB2 = 84 MHz), fastest first. */
static const struct { uint32_t prescaler; const char *mhz; } k_spi_speeds[] = {
    { SPI_BAUDRATEPRESCALER_4,  "21"   },
    { SPI_BAUDRATEPRESCALER_8,  "10.5" },
    { SPI_BAUDRATEPRESCALER_16, "5.25" },
    { SPI_BAUDRATEPRESCALER_32, "2.6"  },
};
#define SPI_SPEEDS   (sizeof k_spi_speeds / sizeof k_spi_speeds[0])
#define SPI_TEST_LEN 64u
#define SPI_TEST_SOCK 7u       /* unused socket: its TX buffer is scratch memory */

static const char *s_spi_mhz = "21";

static void spi_set(uint32_t prescaler)
{
    __HAL_SPI_DISABLE(&hspi1);                 /* HAL re-enables it on the next transfer */
    MODIFY_REG(hspi1.Instance->CR1, SPI_CR1_BR, prescaler);
    hspi1.Init.BaudRatePrescaler = prescaler;
}

/* true if the chip answers AND 2 KB of patterns written into the TX buffer
 * of the unused socket 7 read back unchanged. A wrong version byte or a
 * corrupted write is what makes the library wait forever later. */
static bool spi_test(uint32_t prescaler, uint8_t *ver)
{
    static uint8_t w[SPI_TEST_LEN], r[SPI_TEST_LEN];
    uint32_t k, i, addr;

    spi_set(prescaler);
    *ver = getVERSIONR();
    if (*ver != W5500_VERSION) {
        return false;
    }
    for (k = 0; k < 2048u / SPI_TEST_LEN; k++) {
        for (i = 0; i < SPI_TEST_LEN; i++) {
            w[i] = (uint8_t)((i * 37u + k * 101u) ^ ((k & 1u) ? 0xA5u : 0x5Au));
        }
        addr = ((k * SPI_TEST_LEN) << 8) + ((uint32_t)WIZCHIP_TXBUF_BLOCK(SPI_TEST_SOCK) << 3);
        WIZCHIP_WRITE_BUF(addr, w, SPI_TEST_LEN);
        memset(r, 0, sizeof r);
        WIZCHIP_READ_BUF(addr, r, SPI_TEST_LEN);
        if (memcmp(w, r, SPI_TEST_LEN) != 0 || getVERSIONR() != W5500_VERSION) {
            return false;
        }
    }
    return true;
}

/* Pick the SPI speed: the fastest that passes the test, then one step slower
 * for margin (a speed that only just passes fails now and then over jumper
 * wires). Returns false if no speed works. */
static bool spi_choose(uint8_t *ver_fast, uint8_t *ver_slow)
{
    unsigned i, pick = SPI_SPEEDS;
    uint8_t v = 0;

    /* Use the slower of the first two neighbouring speeds that both pass:
       one step of margin, and a pass followed by a fail at a slower speed
       means the wires are flaky, so keep going down. */
    bool prev_ok = false;
    *ver_fast = *ver_slow = 0;
    for (i = 0; i < SPI_SPEEDS; i++) {
        bool ok = spi_test(k_spi_speeds[i].prescaler, &v);
        if (i == 0u) *ver_fast = v;
        if (i == SPI_SPEEDS - 1u) *ver_slow = v;
        if (ok && prev_ok) {
            pick = i;
            break;
        }
        if (ok && i == SPI_SPEEDS - 1u) {
            pick = i;                          /* only the slowest passed */
        }
        prev_ok = ok;
    }
    if (pick == SPI_SPEEDS) {
        spi_set(k_spi_speeds[0].prescaler);
        return false;
    }
    spi_set(k_spi_speeds[pick].prescaler);
    s_spi_mhz = k_spi_speeds[pick].mhz;
    return true;
}

/* DHCP callbacks. The library defaults for "address changed" and "address
 * conflict" do a software reset of the W5500, which also wipes our socket
 * buffer sizes and TCP timeouts; ours only set or log the address. */
extern void default_ip_assign(void);           /* dhcp.c: SIPR, SUBR, GAR from the lease */

static void on_dhcp_assign(void)
{
    default_ip_assign();
}

static void on_dhcp_conflict(void)
{
    uint8_t ip[4];

    getIPfromDHCP(ip);
    bio_log("DHCP: address %u.%u.%u.%u is already used by another device; asking again\r\n",
            ip[0], ip[1], ip[2], ip[3]);
}

/* Reset and set up the W5500. Returns false (and touches nothing else) if
 * the chip does not answer: without it the SPI lines float, the library
 * reads garbage ("link up") and then waits forever for socket states, so
 * the main loop would hang and the watchdog would reset the board. */
static bool hw_init(void)
{
    const net_config_t *cfg = s_cfg;
    uint8_t sizes[8] = { 2, 2, 2, 2, 2, 2, 2, 2 };   /* 2 KB per socket */
    uint8_t ver, ver_slow;

    disco_accel_off();
    HAL_GPIO_WritePin(W5500_RST_GPIO_Port, W5500_RST_Pin, GPIO_PIN_RESET);
    HAL_Delay(2);
    HAL_GPIO_WritePin(W5500_RST_GPIO_Port, W5500_RST_Pin, GPIO_PIN_SET);
    HAL_Delay(60);

    reg_wizchip_cs_cbfunc(cs_sel, cs_desel);
    reg_wizchip_spi_cbfunc(spi_rb, spi_wb);
    reg_wizchip_spiburst_cbfunc(spi_rbuf, spi_wbuf);

    if (!spi_choose(&ver, &ver_slow)) {
        if (!s_hw_reported) {
            if (ver == W5500_VERSION || ver_slow == W5500_VERSION) {
                bio_log("W5500 answers, but the SPI data test failed at every speed: "
                        "check GND and 3.3 V wires (power dips?); retrying every 5 s\r\n");
            } else {
                bio_log("W5500 not found (VERSIONR = 0x%02X at 21 MHz, 0x%02X at 2.6 MHz, expect 0x04): "
                        "check wiring and 3.3 V; retrying every 5 s\r\n", ver, ver_slow);
            }
            s_hw_reported = true;
        }
        return false;
    }
    bio_log("W5500 found (SPI %s MHz)\r\n", s_spi_mhz);
    s_hw_reported = false;
    wizchip_init(sizes, sizes);

    /* short TCP timeouts: about 200 ms x 3 retries, so a dead server fails fast.
       RTR = 2001, not the reset default 2000: if it reads 2000 later, the chip
       has reset itself (power dip) and lost all our settings. */
    setRTR(W5500_RTR_MARK);
    setRCR(3);

    memset(&s_info, 0, sizeof s_info);
    memcpy(s_info.mac, s_mac, 6);
    s_link = false;
    s_ip_ok = false;
    s_mqtt.isconnected = 0;
    if (cfg->use_dhcp) {
        s_info.dhcp = NETINFO_DHCP;
        wizchip_setnetinfo(&s_info);
        DHCP_init(SOCK_DHCP, s_dhcp_buf);
        reg_dhcp_cbfunc(on_dhcp_assign, on_dhcp_assign, on_dhcp_conflict);
    } else {
        s_info.dhcp = NETINFO_STATIC;
        memcpy(s_info.ip, cfg->static_ip, 4);
        memcpy(s_info.sn, cfg->static_mask, 4);
        memcpy(s_info.gw, cfg->static_gw, 4);
        wizchip_setnetinfo(&s_info);
        s_ip_ok = true;
    }
    s_t_retry = HAL_GetTick() - RECONNECT_MS;
    return true;
}

void net_init(const net_config_t *cfg, const uint8_t mac[6])
{
    s_cfg = cfg;
    memcpy(s_mac, mac, 6);
    s_hw_ok = hw_init();
    s_t_hw = HAL_GetTick();
}

void net_poll(void)
{
    uint32_t now = HAL_GetTick();

    diag_stage(DIAG_NET_LINK);
    if (!s_hw_ok) {                       /* no W5500: retry now and then, stay offline */
        if ((uint32_t)(now - s_t_hw) >= HW_RETRY_MS) {
            s_t_hw = now;
            s_hw_ok = hw_init();
        }
        s_state = NET_DOWN;
        diag_stage(DIAG_APP);
        return;
    }
    if ((uint32_t)(now - s_t_link) >= LINK_CHECK_MS) {
        bool link;
        s_t_link = now;
        uint8_t ver = getVERSIONR();
        bool lost_settings = ver == W5500_VERSION && getRTR() != W5500_RTR_MARK;
        if (ver != W5500_VERSION || lost_settings) {   /* loose wire, no power, or a power dip */
            bio_log(lost_settings ? "W5500 reset itself (lost its settings): power dip on its 3.3 V?\r\n"
                                  : "W5500 stopped answering\r\n");
            s_hw_ok = false;
            s_t_hw = now;
            s_link = false;
            s_mqtt.isconnected = 0;          /* do not talk to the missing chip */
            s_state = NET_DOWN;
            diag_stage(DIAG_APP);
            return;
        }
        link = (wizphy_getphylink() == PHY_LINK_ON);
        if (link != s_link) {
            s_link = link;
            bio_log("ethernet link %s\r\n", link ? "up" : "down");
            if (!link) {
                mqtt_close();
            }
        }
    }
    if (!s_link) {
        s_state = NET_DOWN;
        diag_stage(DIAG_APP);
        return;
    }

    diag_stage(DIAG_NET_DHCP);
    if (s_cfg->use_dhcp) {
        /* DHCP's 1 s clock runs from the 1 ms interrupt (net_tick_1ms):
           the library busy-waits on it after an address conflict. */
        switch (DHCP_run()) {
        case DHCP_IP_CHANGED:
            getIPfromDHCP(s_info.ip);
            bio_log("DHCP address changed to %u.%u.%u.%u\r\n", s_info.ip[0], s_info.ip[1],
                    s_info.ip[2], s_info.ip[3]);
            mqtt_close();                    /* reconnect from the new address */
            s_ip_ok = true;
            break;
        case DHCP_IP_ASSIGN:
        case DHCP_IP_LEASED:
            if (!s_ip_ok) {
                getIPfromDHCP(s_info.ip);
                bio_log("DHCP address %u.%u.%u.%u\r\n", s_info.ip[0], s_info.ip[1],
                        s_info.ip[2], s_info.ip[3]);
            }
            s_ip_ok = true;
            break;
        case DHCP_FAILED:
            s_ip_ok = false;
            break;
        default:
            break;
        }
    }
    if (!s_ip_ok) {
        s_state = NET_LINK_UP;
        diag_stage(DIAG_APP);
        return;
    }

    /* configuration web page */
    diag_stage(DIAG_NET_HTTP);
    http_poll();

    /* time */
    diag_stage(DIAG_NET_SNTP);
    if ((uint32_t)(now - s_t_sntp) >= (!s_time_ok ? SNTP_RETRY_MS
                                       : clk_lse_ok() ? SNTP_RESYNC_MS : SNTP_RESYNC_LSI_MS)) {
        s_t_sntp = now;
        sntp_request();
    }
    sntp_poll();

    /* MQTT session */
    if (!s_mqtt.isconnected && (uint32_t)(now - s_t_retry) >= RECONNECT_MS) {
        s_t_retry = now;
        mqtt_try_connect();
    }
    if (s_mqtt.isconnected) {
        diag_stage(DIAG_NET_MQTT_YIELD);
        mqtt_fail_reason = NULL;
        if (MQTTYield(&s_mqtt, 1) != SUCCESS) {
            bio_log("MQTT: closing, %s\r\n", mqtt_fail_reason ? mqtt_fail_reason : "receive failed");
            mqtt_close();
        } else if (getSn_SR(SOCK_MQTT) != SOCK_ESTABLISHED) {
            bio_log("MQTT: closed by the server or network (socket 0x%02X)\r\n", getSn_SR(SOCK_MQTT));
            mqtt_close();
        }
    }
    s_state = s_mqtt.isconnected ? NET_CONNECTED : NET_LINK_UP;
    diag_stage(DIAG_APP);
    deliver_queued();
}

net_state_t net_state(void) { return s_state; }

bool net_publish(const char *topic, const char *payload, size_t len)
{
    MQTTMessage m;

    if (s_state != NET_CONNECTED) {
        return false;
    }
    memset(&m, 0, sizeof m);
    m.qos = QOS1;
    m.retained = 0;
    m.payload = (void *)payload;
    m.payloadlen = len;
    diag_stage(DIAG_NET_PUBLISH);
    mqtt_fail_reason = NULL;
    if (MQTTPublish(&s_mqtt, topic, &m) != SUCCESS) {
        bio_log("MQTT: publish failed, %s; closing\r\n", mqtt_fail_reason ? mqtt_fail_reason : "?");
        mqtt_close();
        s_state = NET_LINK_UP;
        diag_stage(DIAG_APP);
        return false;
    }
    diag_stage(DIAG_APP);
    return true;
}

static void on_message(MessageData *md)
{
    size_t tl = (size_t)md->topicName->lenstring.len, pl = md->message->payloadlen;
    unsigned slot;

    if (s_rxq_count >= RXQ_SLOTS || tl + pl > sizeof s_rxq[0].data) {
        s_rxq_dropped++;
        return;
    }
    slot = (s_rxq_head + s_rxq_count) % RXQ_SLOTS;
    memcpy(s_rxq[slot].data, md->topicName->lenstring.data, tl);
    memcpy(s_rxq[slot].data + tl, md->message->payload, pl);
    s_rxq[slot].tlen = (uint16_t)tl;
    s_rxq[slot].plen = (uint16_t)pl;
    s_rxq_count++;
}

/* Hand queued messages to the application, outside the MQTT library. */
static void deliver_queued(void)
{
    if (s_rxq_dropped) {
        bio_log("MQTT: %lu incoming message(s) dropped, queue full\r\n", (unsigned long)s_rxq_dropped);
        s_rxq_dropped = 0;
    }
    while (s_rxq_count) {
        unsigned slot = s_rxq_head;
        s_rxq_head = (uint8_t)((s_rxq_head + 1u) % RXQ_SLOTS);
        s_rxq_count--;
        if (s_rx_cb != NULL) {
            s_rx_cb(s_rxq[slot].data, s_rxq[slot].tlen,
                    (const uint8_t *)s_rxq[slot].data + s_rxq[slot].tlen, s_rxq[slot].plen);
        }
    }
}

void net_set_rx_handler(net_rx_cb_t cb) { s_rx_cb = cb; }

bool net_subscribe(const char *topic_filter)
{
    if (!s_mqtt.isconnected) {
        return false;
    }
    return MQTTSubscribe(&s_mqtt, topic_filter, QOS1, on_message) == SUCCESS;
}

void net_get_ip(uint8_t ip[4]) { getSIPR(ip); }

uint8_t net_hw_version(void) { return getVERSIONR(); }
bool    net_hw_link(void)    { return wizphy_getphylink() == PHY_LINK_ON; }

/* Time base for the wait limits added to ioLibrary's socket.c. */
uint32_t wiz_millis(void) { return HAL_GetTick(); }

void net_tick_1ms(void)
{
    MilliTimer_Handler();
    if (++s_dhcp_ms >= 1000u) {
        s_dhcp_ms = 0;
        DHCP_time_handler();                 /* WIZnet: call every 1 s from a timer */
    }
}
