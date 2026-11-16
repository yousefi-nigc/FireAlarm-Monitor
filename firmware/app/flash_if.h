/*
 * Serial NOR flash interface (W25Q64 on the board, RAM fake in tests).
 * NOR rules: erase sets a 4 KB sector to 0xFF; program can only clear bits;
 * a single program call must not cross a 256-byte page boundary.
 */
#ifndef FLASH_IF_H
#define FLASH_IF_H

#include <stdbool.h>
#include <stdint.h>

#define FL_SECTOR_SIZE  4096u
#define FL_PAGE_SIZE    256u

/* Detect the chip. Returns false if it does not answer; *size_bytes = capacity. */
bool fl_init(uint32_t *size_bytes);
bool fl_read(uint32_t addr, void *buf, uint32_t len);
bool fl_program(uint32_t addr, const void *buf, uint32_t len);
bool fl_erase_sector(uint32_t addr);

#endif /* FLASH_IF_H */
