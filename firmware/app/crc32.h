#ifndef CRC32_H
#define CRC32_H

#include <stdint.h>

/* CRC-32 (IEEE 802.3, reflected, poly 0xEDB88320). */
uint32_t crc32_calc(const void *data, uint32_t len);

#endif /* CRC32_H */
