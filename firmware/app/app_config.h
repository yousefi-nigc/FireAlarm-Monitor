/*
 * FAM-GW firmware - application configuration.
 * All timing values are in milliseconds.
 * Message keys follow docs/04-message-format.md.
 */
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#define APP_FW_VERSION          "0.3.2"

/* Bench test of the automatic rollback. 1 = this firmware never connects to
 * the server and ends its trial after 2 minutes (not 15), so after 3 restarts
 * the bootloader must restore the previous version. Never 1 in a real build. */
#define APP_TEST_ROLLBACK       0

/* Inputs: 8 isolated inputs + tamper switch as channel 8 */
#define APP_NUM_INPUTS          8u
#define APP_CH_TAMPER           8u
#define APP_NUM_CHANNELS        9u

#define APP_INPUT_POLL_MS       10u      /* sample period of the inputs        */
#define APP_DEBOUNCE_MS         200u     /* a change must be stable this long   */
#define APP_HEARTBEAT_MS        30000u   /* full state every 30 s               */
#define APP_V24_SAMPLE_MS       1000u    /* 24 V measurement period             */
#define APP_FACTORY_HOLD_MS     10000u   /* hold factory button 10 s            */
#define APP_NET_LOST_ERROR_MS   300000u  /* ERROR LED after 5 min without server */

/* RAM queue: used only if the flash chip does not answer, or a write fails. */
#define APP_EVENT_QUEUE_LEN     64u

/* Persistent event log in the W25Q64: first 256 KB (64 sectors, 8192 events).
 * The rest of the 8 MB is reserved for configuration and the OTA image. */
#define APP_ELOG_BASE           0x000000u
#define APP_ELOG_SECTORS        64u

/* Settings: two 4 KB sectors right after the event log. */
#define APP_CFG_BASE            0x040000u

/* Server CA certificate entered on the web page: one 4 KB sector after the settings. */
#define APP_CA_BASE             0x042000u

/* Web configuration page */
#define APP_WEB_PORT            80u
#define APP_WEB_USER            "admin"
#define APP_WEB_MAX_FAILS       5u        /* wrong passwords before lockout */
#define APP_WEB_LOCKOUT_MS      60000u
#define APP_REBOOT_DELAY_MS     1000u     /* after saving, let the reply go out */

/* 24 V sense: 100k / 10k divider into a 12-bit ADC with 3.3 V reference.
 * Result is in tenths of a volt to avoid floating point in printf. */
#define APP_V24_DIV_NUM         110u
#define APP_V24_DIV_DEN         10u
#define APP_ADC_VREF_MV         3300u
#define APP_ADC_FULL_SCALE      4095u

/* MQTT topics (ThingsBoard device API) */
#define APP_TOPIC_TELEMETRY     "v1/devices/me/telemetry"
#define APP_TOPIC_ATTRIBUTES    "v1/devices/me/attributes"

/* Telemetry keys of inputs IN1..IN8, then tamper */
#define APP_INPUT_KEYS { "fire", "fault", "ac_fail", "battery_low", \
                         "in5", "in6", "in7", "in8", "tamper" }

/* Defaults until the configuration web page and flash storage exist */
#define APP_DEFAULT_SERVER_IP   { 192, 168, 1, 100 }
#define APP_DEFAULT_SERVER_PORT 8883u     /* MQTT over TLS */
#define APP_DEFAULT_USE_TLS     1
#define APP_TLS_HOSTNAME        "fam-server"   /* name in the server certificate (server/tls) */
#define APP_DEFAULT_CLIENT_ID   "TEH-000"
#define APP_DEFAULT_TOKEN       "PUT_DEVICE_ACCESS_TOKEN_HERE"
#define APP_DEFAULT_NTP_IP      { 192, 168, 1, 1 }
#define APP_USE_DHCP            1

#endif /* APP_CONFIG_H */
