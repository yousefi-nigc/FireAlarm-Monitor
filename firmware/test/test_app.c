/*
 * Unit tests of the application layer with a fake board and fake network.
 * Portable C: runs on a PC (gcc/clang) or in the Keil uVision simulator.
 * Result: g_test_pass / g_test_fail; failing checks are printed via bio_log.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "app.h"
#include "app_config.h"
#include "board_io.h"
#include "event_log.h"
#include "event_queue.h"
#include "flash_if.h"
#include "inputs.h"
#include "net_if.h"
#include "telemetry.h"

volatile int g_test_pass, g_test_fail, g_test_done;
volatile int g_first_fail_line;

#define CHECK(c) do { if (c) { g_test_pass++; } else { g_test_fail++; \
    if (!g_first_fail_line) g_first_fail_line = __LINE__; \
    printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* ------------------------------------------------------------ fake board */
static uint32_t f_now;
static uint16_t f_channels;
static uint16_t f_v24_raw = 3080;     /* about 27.3 V */
static uint64_t f_unix;
static bool     f_leds[4];
static int      f_factory_resets;

uint32_t bio_millis(void) { return f_now; }
uint16_t bio_read_channels(void) { return f_channels; }
bool bio_factory_button(void) { return false; }
uint16_t bio_read_v24_raw(void) { return f_v24_raw; }
void bio_led(bio_led_t led, bool on) { f_leds[led] = on; }
void bio_watchdog_kick(void) { }
void bio_tick_1ms(void) { }
uint64_t bio_unix_ms(void) { return f_unix ? f_unix + f_now : 0; }
void bio_set_unix_ms(uint64_t ms) { f_unix = ms - f_now; }
bool bio_read_mac(uint8_t mac[6]) { static const uint8_t m[6] = {0,4,0xA3,1,2,3}; memcpy(mac, m, 6); return true; }
void bio_factory_reset(void) { f_factory_resets++; }
const char *bio_boot_reason(void) { return "power_on"; }
void bio_log(const char *fmt, ...) { (void)fmt; }

/* ------------------------------------------------- fake NOR flash (16 KB) */
#define FAKE_FLASH_SIZE (4u * FL_SECTOR_SIZE)
static uint8_t f_flash[FAKE_FLASH_SIZE];
static bool    f_flash_present = true;

static void fake_flash_erase_all(void) { memset(f_flash, 0xFF, sizeof f_flash); }

bool fl_init(uint32_t *size_bytes) { *size_bytes = FAKE_FLASH_SIZE; return f_flash_present; }
bool fl_read(uint32_t addr, void *buf, uint32_t len)
{
    if (addr + len > FAKE_FLASH_SIZE) return false;
    memcpy(buf, &f_flash[addr], len);
    return true;
}
bool fl_program(uint32_t addr, const void *buf, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    uint32_t i;
    if (addr + len > FAKE_FLASH_SIZE || (addr % FL_PAGE_SIZE) + len > FL_PAGE_SIZE) return false;
    for (i = 0; i < len; i++) f_flash[addr + i] &= p[i];      /* NOR: only 1 -> 0 */
    return true;
}
bool fl_erase_sector(uint32_t addr)
{
    addr &= ~(FL_SECTOR_SIZE - 1u);
    if (addr >= FAKE_FLASH_SIZE) return false;
    memset(&f_flash[addr], 0xFF, FL_SECTOR_SIZE);
    return true;
}

/* ---------------------------------------------------------- fake network */
static net_state_t f_net = NET_DOWN;
static char  f_last_topic[40], f_last_payload[400];
static int   f_publish_count, f_attr_count;

void net_init(const net_config_t *cfg, const uint8_t mac[6]) { (void)cfg; (void)mac; }
void net_poll(void) { }
net_state_t net_state(void) { return f_net; }
void net_get_ip(uint8_t ip[4]) { ip[0] = 10; ip[1] = 0; ip[2] = 0; ip[3] = 7; }
void net_tick_1ms(void) { }
bool net_publish(const char *topic, const char *payload, size_t len)
{
    if (f_net != NET_CONNECTED) return false;
    snprintf(f_last_topic, sizeof f_last_topic, "%s", topic);
    snprintf(f_last_payload, sizeof f_last_payload, "%.*s", (int)len, payload);
    if (strcmp(topic, APP_TOPIC_ATTRIBUTES) == 0) f_attr_count++; else f_publish_count++;
    return true;
}

static void run_ms(uint32_t ms) { uint32_t end = f_now + ms; while (f_now < end) { f_now += 5; app_poll(); } }

/* ------------------------------------------------------------------ tests */
static void test_debounce(void)
{
    inputs_t in;
    inputs_init(&in, 9, 200, 0x000);
    CHECK(inputs_update(&in, 0x001, 1000) == 0);       /* first sample of change */
    CHECK(inputs_update(&in, 0x001, 1150) == 0);       /* not stable long enough */
    CHECK(inputs_update(&in, 0x001, 1200) == 0x001);   /* 200 ms -> confirmed    */
    CHECK(inputs_state(&in) == 0x001);
    /* a 100 ms glitch is ignored */
    CHECK(inputs_update(&in, 0x000, 2000) == 0);
    CHECK(inputs_update(&in, 0x001, 2100) == 0);
    CHECK(inputs_update(&in, 0x000, 2150) == 0);
    CHECK(inputs_update(&in, 0x001, 2250) == 0);
    CHECK(inputs_state(&in) == 0x001);
    /* millis wrap-around */
    inputs_init(&in, 9, 200, 0);
    CHECK(inputs_update(&in, 0x100, 0xFFFFFF00u) == 0);
    CHECK(inputs_update(&in, 0x100, 0x00000010u) == 0x100);
}

static void test_queue(void)
{
    static event_queue_t q;
    fam_event_t e, o;
    unsigned i;
    eq_init(&q);
    CHECK(!eq_peek(&q, &o));
    for (i = 0; i < APP_EVENT_QUEUE_LEN + 3u; i++) { e.ts_ms = i; e.channels = 0; e.v24_dv = 0; eq_push(&q, &e); }
    CHECK(eq_count(&q) == APP_EVENT_QUEUE_LEN);
    CHECK(q.dropped == 3u);
    CHECK(eq_peek(&q, &o) && o.ts_ms == 3u);            /* oldest kept is #3 */
    eq_pop(&q);
    CHECK(eq_peek(&q, &o) && o.ts_ms == 4u);
}

static void test_json(void)
{
    char b[300];
    fam_event_t e;
    uint8_t mac[6] = {0x00, 0x04, 0xA3, 0x12, 0x34, 0x56}, ip[4] = {10, 20, 30, 40};
    e.ts_ms = 1763290000123ull; e.channels = 0x101; e.v24_dv = 272;
    CHECK(tm_build_telemetry(b, sizeof b, &e) > 0);
    CHECK(strcmp(b, "{\"ts\":1763290000123,\"values\":{\"fire\":1,\"fault\":0,\"ac_fail\":0,"
                    "\"battery_low\":0,\"in5\":0,\"in6\":0,\"in7\":0,\"in8\":0,\"tamper\":1,"
                    "\"v24\":27.2}}") == 0);
    e.ts_ms = 0; e.channels = 0x002;
    CHECK(tm_build_telemetry(b, sizeof b, &e) > 0);
    CHECK(strncmp(b, "{\"fire\":0,\"fault\":1,", 20) == 0);
    CHECK(tm_build_telemetry(b, 20, &e) == -1);          /* too small */
    CHECK(tm_build_attributes(b, sizeof b, "0.1.0", mac, ip, "power_on") > 0);
    CHECK(strcmp(b, "{\"fw_version\":\"0.1.0\",\"mac\":\"00:04:A3:12:34:56\","
                    "\"ip\":\"10.20.30.40\",\"boot_reason\":\"power_on\"}") == 0);
    CHECK(tm_v24_from_adc(0) == 0);
    CHECK(tm_v24_from_adc(3373) == 299);   /* 3373/4095*3.3*11 = 29.9 V */
    CHECK(tm_v24_from_adc(2730) == 242);   /* 24.2 V */
}

static fam_event_t ev(uint64_t ts) { fam_event_t e; e.ts_ms = ts; e.channels = (uint16_t)(ts & 0x1FF); e.v24_dv = 270; return e; }

static void test_elog(void)
{
    static event_log_t lg;
    fam_event_t e, o;
    uint32_t i;

    /* basic order and persistence across a reboot */
    fake_flash_erase_all();
    CHECK(elog_init(&lg, 0, 64));                 /* clipped to the 4 sectors present */
    CHECK(lg.nrec == 4u * ELOG_REC_PER_SECTOR);
    CHECK(elog_count(&lg) == 0u && !elog_peek(&lg, &o));
    for (i = 1; i <= 3u; i++) { e = ev(i); elog_push(&lg, &e); }
    CHECK(elog_count(&lg) == 3u);
    CHECK(elog_peek(&lg, &o) && o.ts_ms == 1u && o.channels == 1u && o.v24_dv == 270u);
    elog_pop(&lg);
    CHECK(elog_init(&lg, 0, 64));                 /* reboot */
    CHECK(elog_count(&lg) == 2u);
    CHECK(elog_peek(&lg, &o) && o.ts_ms == 2u);   /* sent record is not resent */
    elog_pop(&lg); elog_pop(&lg);
    CHECK(elog_count(&lg) == 0u && !elog_peek(&lg, &o));
    CHECK(elog_init(&lg, 0, 64) && elog_count(&lg) == 0u);
    e = ev(4); elog_push(&lg, &e);                /* sequence continues after reboot */
    CHECK(lg.seq == 4u);

    /* wrap-around: 600 events into 512 slots drops the oldest sector (128) */
    fake_flash_erase_all();
    CHECK(elog_init(&lg, 0, 64));
    for (i = 0; i < 600u; i++) { e = ev(i); elog_push(&lg, &e); }
    CHECK(elog_dropped(&lg) == 128u);
    CHECK(elog_count(&lg) == 472u);
    CHECK(elog_peek(&lg, &o) && o.ts_ms == 128u);
    CHECK(elog_init(&lg, 0, 64) && elog_count(&lg) == 472u);
    CHECK(elog_peek(&lg, &o) && o.ts_ms == 128u);

    /* power loss in the middle of a write: torn record is ignored */
    fake_flash_erase_all();
    CHECK(elog_init(&lg, 0, 64));
    e = ev(10); elog_push(&lg, &e);
    e = ev(11); elog_push(&lg, &e);
    { uint8_t torn[8] = { 0xFE, 0x01, 0xFF, 0xFF, 0x02, 0x00, 0x00, 0x00 };
      CHECK(fl_program(2u * ELOG_REC_SIZE, torn, sizeof torn)); }
    CHECK(elog_init(&lg, 0, 64) && elog_count(&lg) == 2u);
    e = ev(12); elog_push(&lg, &e);               /* skips the damaged slot */
    CHECK(lg.head == 4u);
    CHECK(elog_init(&lg, 0, 64) && elog_count(&lg) == 3u);
    elog_pop(&lg); elog_pop(&lg);
    CHECK(elog_peek(&lg, &o) && o.ts_ms == 12u);

    /* no flash chip: RAM fallback */
    f_flash_present = false;
    CHECK(!elog_init(&lg, 0, 64));
    e = ev(20); elog_push(&lg, &e);
    CHECK(elog_count(&lg) == 1u && elog_peek(&lg, &o) && o.ts_ms == 20u);
    elog_pop(&lg);
    CHECK(elog_count(&lg) == 0u);
    f_flash_present = true;
}

static void test_app_flow(void)
{
    app_status_t st;

    fake_flash_erase_all();
    f_now = 1000; f_channels = 0; f_net = NET_DOWN; f_unix = 0;
    app_init();
    run_ms(1000);
    app_get_status(&st);
    CHECK(st.queued == 0 && f_publish_count == 0);

    /* fire while offline: queued, not lost */
    f_channels = 0x001;
    run_ms(300);
    app_get_status(&st);
    CHECK(st.channels == 0x001);
    CHECK(st.queued == 1u);
    CHECK(f_publish_count == 0);
    f_channels = 0;
    run_ms(300);
    app_get_status(&st);
    CHECK(st.queued == 2u);

    /* power loss while offline: both events survive the reboot */
    app_init();
    run_ms(100);
    app_get_status(&st);
    CHECK(st.queued == 2u);

    /* server comes back: attributes, queued events in order, then heartbeat */
    f_net = NET_CONNECTED;
    run_ms(20);
    app_get_status(&st);
    CHECK(f_attr_count == 1);
    CHECK(st.queued == 0u);
    CHECK(st.sent == 3u);                          /* 2 queued + 1 heartbeat */
    CHECK(strstr(f_last_payload, "\"fire\":0") != NULL);
    CHECK(f_leds[BIO_LED_SERVER]);

    /* heartbeat every 30 s */
    f_publish_count = 0;
    run_ms(APP_HEARTBEAT_MS + 50u);
    CHECK(f_publish_count == 1);

    /* with valid time the event carries a timestamp */
    bio_set_unix_ms(1763290000000ull);
    f_channels = 0x002;
    run_ms(300);
    CHECK(strncmp(f_last_payload, "{\"ts\":17632900", 14) == 0);
    CHECK(strstr(f_last_payload, "\"fault\":1") != NULL);
    CHECK(strcmp(f_last_topic, APP_TOPIC_TELEMETRY) == 0);

    /* ERROR LED after 5 minutes without server */
    f_net = NET_LINK_UP;
    run_ms(APP_NET_LOST_ERROR_MS + 100u);
    CHECK(f_leds[BIO_LED_ERROR]);
    CHECK(!f_leds[BIO_LED_SERVER]);
}

int main(void)
{
    test_debounce();
    test_queue();
    test_json();
    test_elog();
    test_app_flow();
    printf("tests: %d passed, %d failed\n", g_test_pass, g_test_fail);
    g_test_done = 1;
    return g_test_fail != 0;
}
