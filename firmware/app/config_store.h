/*
 * Board settings stored in the W25Q64.
 *
 * Two sectors (A and B) are used alternately. Each save goes to the sector
 * NOT holding the newest copy, with a higher generation number and a CRC.
 * A power loss during a save therefore always leaves the previous copy intact.
 */
#ifndef CONFIG_STORE_H
#define CONFIG_STORE_H

#include <stdbool.h>
#include <stdint.h>

#define CFG_ID_LEN     16u   /* building code incl. terminating zero    */
#define CFG_TOKEN_LEN  48u   /* ThingsBoard access token                */
#define CFG_PASS_LEN   24u   /* web page password                       */

typedef struct {
    char     client_id[CFG_ID_LEN];
    char     token[CFG_TOKEN_LEN];
    char     admin_pass[CFG_PASS_LEN];
    uint8_t  server_ip[4];
    uint16_t server_port;
    uint8_t  use_dhcp;
    uint8_t  use_tls;       /* MQTT over TLS (was reserved, 0 in old settings) */
    uint8_t  ip[4];
    uint8_t  mask[4];
    uint8_t  gw[4];
    uint8_t  ntp_ip[4];
} fam_config_t;

/* Factory settings. Default web password is "FAM-" + last 3 MAC bytes in hex,
 * e.g. FAM-12AB34 (print it on the board label). */
void cfg_defaults(fam_config_t *c, const uint8_t mac[6]);

/* Load the newest valid copy. Returns false (and fills defaults) if none. */
bool cfg_load(fam_config_t *c, const uint8_t mac[6]);

bool cfg_save(const fam_config_t *c);

/* Erase both copies (factory reset). */
void cfg_erase(void);

#endif /* CONFIG_STORE_H */
