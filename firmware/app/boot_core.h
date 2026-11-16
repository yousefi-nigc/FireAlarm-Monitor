/*
 * Bootloader logic, independent of hardware so it can be unit tested.
 * The real bootloader (firmware/bootloader/boot_main.c) provides the
 * flash access functions; the tests provide fakes.
 */
#ifndef BOOT_CORE_H
#define BOOT_CORE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool (*ext_read)(uint32_t addr, void *buf, uint32_t len);
    bool (*ext_program)(uint32_t addr, const void *buf, uint32_t len);  /* within one 256 B page */
    bool (*ext_erase)(uint32_t addr);                                   /* one 4 KB sector */
    bool (*int_erase)(uint32_t addr, uint32_t len);                     /* all sectors in range */
    bool (*int_program)(uint32_t addr, const void *buf, uint32_t len);
    bool (*int_read)(uint32_t addr, void *buf, uint32_t len);
    void (*kick)(void);                                                 /* external watchdog */
    uint32_t app_base;
    uint32_t app_max;
} boot_ops_t;

typedef enum {
    BOOT_NOTHING = 0,       /* nothing to do: start the application */
    BOOT_INSTALLED,         /* new image copied and verified (previous one backed up) */
    BOOT_TRIAL,             /* unconfirmed new image: one more trial boot counted */
    BOOT_ROLLED_BACK,       /* new image never confirmed: previous application restored */
    BOOT_BAD_IMAGE,         /* pending image corrupt: marked BAD, old app kept */
    BOOT_INSTALL_FAILED     /* copy failed: header stays READY, retried next boot */
} boot_result_t;

boot_result_t boot_check_and_install(const boot_ops_t *ops);

/* Plausibility check of a vector table: initial SP in RAM, reset handler
 * inside the application area and in Thumb mode. */
bool boot_vectors_ok(uint32_t sp, uint32_t reset, uint32_t app_base, uint32_t app_max);

#endif /* BOOT_CORE_H */
