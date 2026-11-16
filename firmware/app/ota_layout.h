/*
 * Firmware update layout, shared by the application and the bootloader.
 *
 * Internal flash (STM32F407, 1 MB):
 *   0x08000000  32 KB   bootloader (sectors 0-1)
 *   0x08008000  992 KB  application (sectors 2-11)
 *
 * External W25Q64:
 *   0x100000    4 KB    update header (ota_hdr_t)
 *   0x101000    992 KB  downloaded application image
 *
 *   0x200000    4 KB    backup header (ota_bak_t)
 *   0x201000    992 KB  backup of the previous application (for rollback)
 *
 * Header state byte (bits are only ever cleared, so no erase is needed):
 *   0xFF empty / download in progress
 *   0xFE READY       image complete and verified; bootloader must install it
 *   0xFC INSTALLED   installed, on trial: must connect to the server to confirm
 *   0xF8 CONFIRMED   new application connected to the server and reported
 *   0xF0 ROLLED_BACK new application never confirmed; previous one restored
 *   0xE0 RB_REPORTED rollback reported to the server
 *   0x00 BAD         image failed verification in the bootloader
 *
 * Trial boots: each time the bootloader starts an INSTALLED (unconfirmed)
 * application it clears one more bit of the "boots" byte. After
 * OTA_TRIAL_BOOTS restarts without confirmation it restores the backup.
 */
#ifndef OTA_LAYOUT_H
#define OTA_LAYOUT_H

#include <stdint.h>

#define OTA_APP_BASE        0x08008000u
#define OTA_APP_MAX_SIZE    0x000F8000u
#define OTA_RAM_START       0x20000000u
#define OTA_RAM_END         0x20020000u      /* 128 KB SRAM1+SRAM2 */

#define OTA_EXT_HDR         0x100000u
#define OTA_EXT_IMAGE       0x101000u

#define OTA_MAGIC           0x4154304Fu      /* "O0TA" */
#define OTA_ST_EMPTY        0xFFu
#define OTA_ST_READY        0xFEu
#define OTA_ST_INSTALLED    0xFCu
#define OTA_ST_CONFIRMED    0xF8u
#define OTA_ST_ROLLED_BACK  0xF0u
#define OTA_ST_RB_REPORTED  0xE0u
#define OTA_ST_BAD          0x00u

#define OTA_EXT_BAK_HDR     0x200000u
#define OTA_EXT_BACKUP      0x201000u
#define OTA_BAK_MAGIC       0x4B414246u      /* "FBAK" */

#define OTA_TRIAL_BOOTS     3u               /* restarts allowed before rollback */
#define OTA_TRIAL_TIMEOUT_MS (15u * 60u * 1000u)   /* no server for 15 min: restart */

#define OTA_TITLE           "FAM-GW"         /* firmware title expected from the server */

typedef struct {
    uint32_t magic;
    uint32_t size;          /* image size in bytes */
    uint32_t crc;           /* CRC-32 of the image */
    char     version[16];   /* zero-terminated */
    uint32_t hdr_crc;       /* CRC-32 of the fields above */
    uint8_t  state;         /* changed alone, outside the CRC */
    uint8_t  boots;         /* trial boot counter, one bit cleared per boot */
    uint8_t  pad[2];
} ota_hdr_t;

#define OTA_HDR_CRC_LEN     (4u + 4u + 4u + 16u)
#define OTA_STATE_OFFSET    (OTA_HDR_CRC_LEN + 4u)
#define OTA_BOOTS_OFFSET    (OTA_STATE_OFFSET + 1u)

/* Backup of the application that was running before an update. */
typedef struct {
    uint32_t magic;
    uint32_t size;
    uint32_t crc;           /* CRC-32 of the backup image */
    uint32_t for_crc;       /* CRC of the update this backup was made for */
    uint32_t hdr_crc;       /* CRC-32 of the fields above */
} ota_bak_t;

#define OTA_BAK_CRC_LEN     16u

#endif /* OTA_LAYOUT_H */
