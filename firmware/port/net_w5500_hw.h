/* Low-level W5500 checks for the self-test (call after net_init). */
#ifndef NET_W5500_HW_H
#define NET_W5500_HW_H

#include <stdbool.h>
#include <stdint.h>

uint8_t net_hw_version(void);   /* VERSIONR register, 0x04 for a W5500 */
bool    net_hw_link(void);      /* Ethernet PHY link up */

#endif /* NET_W5500_HW_H */
