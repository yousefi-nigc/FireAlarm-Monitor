/*
 * Network interface used by the application layer.
 * port/net_w5500_mqtt.c implements it with the W5500 and the
 * WIZnet ioLibrary (DHCP, MQTT); test/ fakes it.
 */
#ifndef NET_IF_H
#define NET_IF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    NET_DOWN = 0,       /* no Ethernet link                     */
    NET_LINK_UP,        /* link up, no IP or no MQTT session    */
    NET_CONNECTED       /* MQTT session to the server is open   */
} net_state_t;

typedef struct {
    uint8_t  server_ip[4];
    uint16_t server_port;
    uint8_t  ntp_ip[4];
    bool     use_dhcp;
    bool     use_tls;          /* MQTT over TLS, server name APP_TLS_HOSTNAME */
    uint8_t  static_ip[4];
    uint8_t  static_mask[4];
    uint8_t  static_gw[4];
    const char *client_id;   /* building code, e.g. "TEH-001" */
    const char *token;       /* ThingsBoard device access token */
} net_config_t;

void        net_init(const net_config_t *cfg, const uint8_t mac[6]);
void        net_poll(void);          /* call often; handles DHCP and reconnects */
net_state_t net_state(void);
bool        net_publish(const char *topic, const char *payload, size_t len);

/* Incoming MQTT messages (payload may be binary, not zero-terminated). */
typedef void (*net_rx_cb_t)(const char *topic, size_t topic_len,
                            const uint8_t *payload, size_t len);
void        net_set_rx_handler(net_rx_cb_t cb);
bool        net_subscribe(const char *topic_filter);   /* per session */
void        net_get_ip(uint8_t ip[4]);

/* Call every 1 ms (from the SysTick callback). */
void        net_tick_1ms(void);

#endif /* NET_IF_H */
