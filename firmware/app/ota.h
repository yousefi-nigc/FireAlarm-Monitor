/*
 * Firmware update over MQTT using the ThingsBoard OTA protocol.
 *
 * The server announces new firmware with shared attributes fw_title,
 * fw_version, fw_size, fw_checksum and fw_checksum_algorithm (CRC32).
 * The board downloads it in chunks:
 *   request  v2/fw/request/<id>/chunk/<n>   payload = chunk size
 *   response v2/fw/response/<id>/chunk/<n>  payload = binary data
 * writes it to the external flash, verifies the CRC, the title and the
 * vector table, marks it READY and asks for a reboot. The bootloader
 * installs it. Progress is reported as telemetry fw_state:
 *   DOWNLOADING, DOWNLOADED, VERIFIED, UPDATING, UPDATED or FAILED (+ fw_error).
 */
#ifndef OTA_H
#define OTA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OTA_CHUNK_SIZE      1024u
#define OTA_CHUNK_TIMEOUT   10000u
#define OTA_CHUNK_RETRIES   3u

void ota_init(void);                 /* after flash is available, at boot */
void ota_on_connect(void);           /* every new MQTT session */
void ota_on_message(const char *topic, size_t tlen, const uint8_t *p, size_t len);
void ota_poll(uint32_t now_ms);
bool ota_busy(void);
bool ota_reboot_pending(uint32_t *since_ms);

#endif /* OTA_H */
