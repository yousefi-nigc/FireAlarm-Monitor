/*
 * Server CA certificate entered on the board's web page, kept in the external
 * flash (APP_CA_BASE). With it one firmware serves every company: each board
 * trusts the CA of its own company's server. Without it (or if it is
 * damaged) the TLS layer uses the CA built into the firmware.
 */
#ifndef CA_STORE_H
#define CA_STORE_H

#include <stdbool.h>
#include <stddef.h>

#define CA_PEM_MAX  3000u     /* an EC P-256 CA is about 700 characters, RSA 2048 about 1300 */

/* Copy the stored PEM into pem (NUL-terminated). False if none or damaged. */
bool ca_store_load(char *pem, size_t cap, size_t *len);
/* Store a PEM (already checked with ca_check). False if the flash write failed. */
bool ca_store_save(const char *pem, size_t len);
/* Forget the stored CA: the built-in one is used again. */
void ca_store_erase(void);

/*
 * Implemented by the TLS layer (port/tls_w5500.c, mbedTLS); a stub in the host
 * tests. ca_check parses a NUL-terminated PEM: 0 = a usable CA certificate,
 * 1 = not a readable certificate, 2 = a certificate but not a CA (for example
 * the server's own certificate). info gets "subject, valid until YYYY-MM-DD".
 */
int  ca_check(const char *pem, size_t len, char *info, size_t cap);
/* Same description for the CA built into the firmware. */
void ca_builtin_info(char *info, size_t cap);

#endif /* CA_STORE_H */
