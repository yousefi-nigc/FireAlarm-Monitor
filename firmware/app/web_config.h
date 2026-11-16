/*
 * Configuration web page of the board (served by port/http_w5500.c).
 *
 *   GET  /             status + settings form      (password required)
 *   POST /save         validate, store in flash, reboot
 *   GET  /status.json  machine-readable status     (password required)
 *
 * HTTP Basic authentication, user "admin". After APP_WEB_MAX_FAILS wrong
 * passwords the page is locked for APP_WEB_LOCKOUT_MS. The access token and
 * the password are never sent back to the browser.
 */
#ifndef WEB_CONFIG_H
#define WEB_CONFIG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "config_store.h"

void web_init(fam_config_t *live, const uint8_t mac[6]);

/* 1 = a complete request is in buf, 0 = need more data, -1 = invalid / too big */
int  web_request_complete(const char *buf, size_t len);

/* Build the full HTTP response for one request. Returns its length. */
int  web_handle(const char *req, size_t len, char *out, size_t cap);

/* true once settings were saved and the board should reboot. */
bool web_reboot_pending(uint32_t *saved_at_ms);

#endif /* WEB_CONFIG_H */
