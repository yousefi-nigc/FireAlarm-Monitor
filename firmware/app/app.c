#include <string.h>
#include "app.h"
#include "app_config.h"
#include "board_io.h"
#include "ca_store.h"
#include "config_store.h"
#include "event_log.h"
#include "inputs.h"
#include "ota.h"
#include "telemetry.h"
#include "web_config.h"

static const char *const k_names[APP_NUM_CHANNELS] = APP_INPUT_KEYS;

static struct {
    inputs_t      in;
    event_log_t   log;
    uint8_t       mac[6];
    uint16_t      v24_dv;
    uint32_t      v24_acc;
    uint8_t       v24_n;
    uint32_t      t_input;
    uint32_t      t_v24;
    uint32_t      t_heartbeat;
    uint32_t      t_led;
    uint32_t      t_net_ok;       /* last time the server session was up */
    uint32_t      t_button;       /* press start of the factory button, 0 = released */
    net_state_t   last_net;
    uint8_t       run_led;
    uint32_t      sent;
    char          json[384];
} g;

static fam_config_t g_conf;      /* settings from flash (edited by the web page) */
static net_config_t g_cfg;       /* view of g_conf for the network layer */

const net_config_t *app_net_config(void) { return &g_cfg; }

static void apply_config(void)
{
    memcpy(g_cfg.server_ip, g_conf.server_ip, 4);
    g_cfg.server_port = g_conf.server_port;
    memcpy(g_cfg.ntp_ip, g_conf.ntp_ip, 4);
    g_cfg.use_dhcp = g_conf.use_dhcp != 0u;
    g_cfg.use_tls = g_conf.use_tls != 0u;
    memcpy(g_cfg.static_ip, g_conf.ip, 4);
    memcpy(g_cfg.static_mask, g_conf.mask, 4);
    memcpy(g_cfg.static_gw, g_conf.gw, 4);
    g_cfg.client_id = g_conf.client_id;
    g_cfg.token = g_conf.token;
}

static void snapshot(fam_event_t *e)
{
    e->ts_ms = bio_unix_ms();
    e->channels = inputs_state(&g.in);
    e->v24_dv = g.v24_dv;
}

/* Send queued events oldest first; stop at the first failure. */
static void flush_queue(void)
{
    fam_event_t e;

    while (net_state() == NET_CONNECTED && elog_peek(&g.log, &e)) {
        int n = tm_build_telemetry(g.json, sizeof g.json, &e);
        if (n < 0 || !net_publish(APP_TOPIC_TELEMETRY, g.json, (size_t)n)) {
            return;
        }
        elog_pop(&g.log);
        g.sent++;
    }
}

/* Heartbeats are not stored: a missed one is replaced by the next. */
static void send_heartbeat(void)
{
    fam_event_t e;
    int n;

    snapshot(&e);
    n = tm_build_telemetry(g.json, sizeof g.json, &e);
    if (n > 0 && net_publish(APP_TOPIC_TELEMETRY, g.json, (size_t)n)) {
        g.sent++;
    }
}

static void send_attributes(void)
{
    uint8_t ip[4];
    int n;

    net_get_ip(ip);
    n = tm_build_attributes(g.json, sizeof g.json, APP_FW_VERSION, g.mac, ip, bio_boot_reason());
    if (n > 0) {
        (void)net_publish(APP_TOPIC_ATTRIBUTES, g.json, (size_t)n);
    }
}

static void poll_inputs(uint32_t now)
{
    uint16_t changed;
    unsigned i;

    if ((uint32_t)(now - g.t_input) < APP_INPUT_POLL_MS) {
        return;
    }
    g.t_input = now;
    changed = inputs_update(&g.in, bio_read_channels(), now);
    if (changed != 0u) {
        fam_event_t e;
        uint16_t st = inputs_state(&g.in);
        for (i = 0; i < APP_NUM_CHANNELS; i++) {
            if (changed & (1u << i)) {
                bio_log("input %s = %u\r\n", k_names[i], (unsigned)((st >> i) & 1u));
            }
        }
        snapshot(&e);
        elog_push(&g.log, &e); /* stored in flash first, so a power loss cannot lose it */
        flush_queue();         /* and sent at once when online */
    }
}

static void poll_v24(uint32_t now)
{
    if ((uint32_t)(now - g.t_v24) < APP_V24_SAMPLE_MS / 8u) {
        return;
    }
    g.t_v24 = now;
    g.v24_acc += bio_read_v24_raw();
    if (++g.v24_n >= 8u) {                    /* average of 8 samples per second */
        g.v24_dv = tm_v24_from_adc((uint16_t)(g.v24_acc / 8u));
        g.v24_acc = 0;
        g.v24_n = 0;
    }
}

static void poll_net(uint32_t now)
{
    net_state_t ns;

    net_poll();
    ns = net_state();
    if (ns == NET_CONNECTED) {
        g.t_net_ok = now;
        if (g.last_net != NET_CONNECTED) {
            bio_log("server connected, %u queued\r\n", (unsigned)elog_count(&g.log));
            send_attributes();
            ota_on_connect();
            g.t_heartbeat = now - APP_HEARTBEAT_MS;   /* heartbeat right away */
        }
        flush_queue();
        if ((uint32_t)(now - g.t_heartbeat) >= APP_HEARTBEAT_MS && elog_count(&g.log) == 0u) {
            g.t_heartbeat = now;
            send_heartbeat();
        }
    } else if (g.last_net == NET_CONNECTED) {
        bio_log("server connection lost\r\n");
    }
    g.last_net = ns;
}

static void poll_ui(uint32_t now)
{
    net_state_t ns = net_state();

    if ((uint32_t)(now - g.t_led) >= 500u) {      /* RUN blinks at 1 Hz */
        g.t_led = now;
        g.run_led ^= 1u;
        bio_led(BIO_LED_RUN, g.run_led != 0u);
    }
    bio_led(BIO_LED_LINK, ns != NET_DOWN);
    bio_led(BIO_LED_SERVER, ns == NET_CONNECTED);
    bio_led(BIO_LED_ERROR, (uint32_t)(now - g.t_net_ok) >= APP_NET_LOST_ERROR_MS
                           || elog_dropped(&g.log) != 0u);

    if (bio_factory_button()) {
        if (g.t_button == 0u) {
            g.t_button = now | 1u;                    /* never 0 while pressed */
        } else if ((uint32_t)(now - g.t_button) >= APP_FACTORY_HOLD_MS) {
            bio_log("factory reset\r\n");
            cfg_erase();
            ca_store_erase();                         /* back to the built-in CA too */
            bio_reboot();
        }
    } else {
        g.t_button = 0;
    }

    {   /* settings saved on the web page: reboot once the reply has gone out */
        uint32_t saved_at;
        if (web_reboot_pending(&saved_at) && (uint32_t)(now - saved_at) >= APP_REBOOT_DELAY_MS) {
            bio_reboot();
        }
        if (ota_reboot_pending(&saved_at) && (uint32_t)(now - saved_at) >= APP_REBOOT_DELAY_MS) {
            bio_reboot();                     /* the bootloader installs the new image */
        }
    }
}

void app_init(void)
{
    uint32_t now = bio_millis();

    memset(&g, 0, sizeof g);
    if (elog_init(&g.log, APP_ELOG_BASE, APP_ELOG_SECTORS)) {
        bio_log("event log: flash, %u unsent\r\n", (unsigned)elog_count(&g.log));
    } else {
        bio_log("event log: flash not found, using RAM\r\n");
    }
    ota_init();
    net_set_rx_handler(ota_on_message);
    inputs_init(&g.in, APP_NUM_CHANNELS, APP_DEBOUNCE_MS, bio_read_channels());
    g.v24_dv = tm_v24_from_adc(bio_read_v24_raw());
    if (!bio_read_mac(g.mac)) {
        /* locally administered fallback so the board still works */
        static const uint8_t fallback[6] = { 0x02, 0x46, 0x41, 0x4D, 0x00, 0x01 };
        memcpy(g.mac, fallback, sizeof fallback);
        bio_log("MAC EEPROM not found, using fallback\r\n");
    }
    if (cfg_load(&g_conf, g.mac)) {
        bio_log("settings loaded, building %s\r\n", g_conf.client_id);
    } else {
        bio_log("no settings in flash: factory defaults, web password %s\r\n", g_conf.admin_pass);
    }
    apply_config();
    web_init(&g_conf, g.mac);
    g.t_input = g.t_v24 = g.t_led = g.t_net_ok = now;
    g.t_heartbeat = now;
    g.last_net = NET_DOWN;
    bio_log("FAM-GW %s boot (%s), inputs 0x%03X\r\n", APP_FW_VERSION,
            bio_boot_reason(), (unsigned)inputs_state(&g.in));
    net_init(&g_cfg, g.mac);
}

void app_poll(void)
{
    uint32_t now = bio_millis();

    poll_inputs(now);
    poll_v24(now);
    poll_net(now);
    ota_poll(now);
    poll_ui(now);
    bio_watchdog_kick();     /* only reached while the main loop is alive */
}

void app_get_status(app_status_t *st)
{
    st->channels = inputs_state(&g.in);
    st->v24_dv = g.v24_dv;
    st->queued = (uint16_t)elog_count(&g.log);
    st->dropped = elog_dropped(&g.log);
    st->sent = g.sent;
}
