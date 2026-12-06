/*
 * TLS over a W5500 socket for the MQTT client (see tls_w5500.h).
 *
 * mbedTLS allocates from a static pool (no system heap). The server must
 * present a certificate for the name APP_TLS_HOSTNAME signed by the trusted
 * CA: the one entered on the board's web page (app/ca_store.c) if there is
 * one, otherwise the CA built in (app/fam_ca_cert.h).
 */
#include <stdio.h>
#include <string.h>
#include "main.h"
#include "board_io.h"
#include "socket.h"
#include "tls_w5500.h"
#include "fam_ca_cert.h"
#include "ca_store.h"
#include "mbedtls/x509.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/memory_buffer_alloc.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"

#define HANDSHAKE_TIMEOUT_MS  15000u
#define ERR_CONN_RESET        (-0x0050)

static unsigned char s_heap[40 * 1024];
static bool s_global_ok, s_active;
static int  s_sock;
static mbedtls_entropy_context  s_entropy;
static mbedtls_ctr_drbg_context s_drbg;
static mbedtls_x509_crt         s_ca;
static mbedtls_ssl_config       s_conf;
static mbedtls_ssl_context      s_ssl;
static const int k_suites[] = { MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, 0 };

/* -------------------------------------------------- socket I/O for mbedTLS */

static int bio_send(void *ctx, const unsigned char *buf, size_t len)
{
    int32_t n;
    (void)ctx;
    if (getSn_SR(s_sock) != SOCK_ESTABLISHED) return ERR_CONN_RESET;
    n = send((uint8_t)s_sock, (uint8_t *)buf, (uint16_t)(len > 2048u ? 2048u : len));
    return n > 0 ? (int)n : ERR_CONN_RESET;
}

static int bio_recv(void *ctx, unsigned char *buf, size_t len)
{
    uint16_t avail;
    int32_t n;
    (void)ctx;
    avail = getSn_RX_RSR(s_sock);
    if (avail == 0u) {
        return getSn_SR(s_sock) == SOCK_ESTABLISHED ? MBEDTLS_ERR_SSL_WANT_READ : ERR_CONN_RESET;
    }
    if (len > avail) len = avail;
    n = recv((uint8_t)s_sock, buf, (uint16_t)len);
    return n > 0 ? (int)n : ERR_CONN_RESET;
}

/* ------------------------------------------------- MQTT Network functions */

static int tls_read(Network *n, unsigned char *buf, int len, long timeout_ms)
{
    uint32_t t0 = HAL_GetTick(), limit = timeout_ms > 0 ? (uint32_t)timeout_ms : 1000u;
    int got = 0;
    (void)n;

    /* same contract as w5x00_read: nothing available -> 0 */
    if (mbedtls_ssl_get_bytes_avail(&s_ssl) == 0u && getSn_RX_RSR(s_sock) == 0u) {
        return 0;
    }
    while (got < len) {
        int r = mbedtls_ssl_read(&s_ssl, buf + got, (size_t)(len - got));
        if (r > 0) {
            got += r;
        } else if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) {
            if ((uint32_t)(HAL_GetTick() - t0) >= limit) break;
        } else {
            return -1;                         /* closed or TLS error */
        }
    }
    return got;
}

static int tls_write(Network *n, unsigned char *buf, int len, long timeout_ms)
{
    uint32_t t0 = HAL_GetTick(), limit = timeout_ms > 0 ? (uint32_t)timeout_ms : 1000u;
    int done = 0;
    (void)n;

    while (done < len) {
        int r = mbedtls_ssl_write(&s_ssl, buf + done, (size_t)(len - done));
        if (r > 0) {
            done += r;
        } else if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) {
            if ((uint32_t)(HAL_GetTick() - t0) >= limit) break;
        } else {
            return -1;
        }
    }
    return done;
}

static void tls_disconnect(Network *n)
{
    tls_stop();
    disconnect((uint8_t)n->my_socket);
}

/* ----------------------------------------------------- CA certificates */

static void heap_init(void)
{
    static bool done;
    if (!done) {
        mbedtls_memory_buffer_alloc_init(s_heap, sizeof s_heap);
        done = true;
    }
}

static void describe(const mbedtls_x509_crt *c, char *info, size_t cap)
{
    int n = mbedtls_x509_dn_gets(info, cap, &c->subject);
    if (n < 0) {
        n = 0;
        info[0] = '\0';
    }
    if ((size_t)n < cap) {
        (void)snprintf(info + n, cap - (size_t)n, ", valid until %04d-%02d-%02d",
                       c->valid_to.year, c->valid_to.mon, c->valid_to.day);
    }
}

int ca_check(const char *pem, size_t len, char *info, size_t cap)
{
    mbedtls_x509_crt c;
    int r, res;

    if (cap) info[0] = '\0';
    if (strstr(pem, "-----BEGIN CERTIFICATE-----") == NULL) {
        return 1;
    }
    heap_init();
    mbedtls_x509_crt_init(&c);
    r = mbedtls_x509_crt_parse(&c, (const unsigned char *)pem, len + 1u);   /* PEM: length with the NUL */
    if (r != 0 || c.version == 0) {
        res = 1;
    } else {
        if (cap) describe(&c, info, cap);
        res = c.ca_istrue ? 0 : 2;
    }
    mbedtls_x509_crt_free(&c);
    return res;
}

void ca_builtin_info(char *info, size_t cap)
{
    if (ca_check(fam_ca_cert_pem, sizeof fam_ca_cert_pem - 1u, info, cap) != 0 && cap) {
        (void)snprintf(info, cap, "(unreadable)");
    }
}

/* ----------------------------------------------------------------- setup */

static bool load_ca(void)
{
    static char pem[CA_PEM_MAX + 1u];
    char info[96];
    size_t len = 0;
    int r;

    if (ca_store_load(pem, sizeof pem, &len)) {
        r = mbedtls_x509_crt_parse(&s_ca, (const unsigned char *)pem, len + 1u);
        if (r == 0) {
            describe(&s_ca, info, sizeof info);
            bio_log("TLS: trusting the CA entered on the web page: %s\r\n", info);
            return true;
        }
        bio_log("TLS: CA entered on the web page is unreadable (-0x%04X), using the built-in CA\r\n", -r);
        mbedtls_x509_crt_free(&s_ca);
        mbedtls_x509_crt_init(&s_ca);
    }
    r = mbedtls_x509_crt_parse(&s_ca, (const unsigned char *)fam_ca_cert_pem, sizeof fam_ca_cert_pem);
    if (r != 0) {
        bio_log("TLS: CA certificate invalid (-0x%04X)\r\n", -r);
        return false;
    }
#ifdef FAM_CA_IS_LOCAL
    bio_log("TLS: trusting the CA of the server PC this firmware was built on\r\n");
#else
    bio_log("TLS: trusting the project CA (server/tls/ca.pem)\r\n");
#endif
    return true;
}

static bool global_init(void)
{
    static const char pers[] = "FAM-GW";
    int r;

    if (s_global_ok) return true;
    heap_init();
    mbedtls_entropy_init(&s_entropy);
    mbedtls_ctr_drbg_init(&s_drbg);
    mbedtls_x509_crt_init(&s_ca);
    mbedtls_ssl_config_init(&s_conf);

    r = mbedtls_ctr_drbg_seed(&s_drbg, mbedtls_entropy_func, &s_entropy,
                              (const unsigned char *)pers, sizeof pers - 1u);
    if (r != 0) { bio_log("TLS: random generator failed (-0x%04X)\r\n", -r); return false; }
    if (!load_ca()) return false;
    r = mbedtls_ssl_config_defaults(&s_conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT);
    if (r != 0) return false;
    mbedtls_ssl_conf_authmode(&s_conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&s_conf, &s_ca, NULL);
    mbedtls_ssl_conf_rng(&s_conf, mbedtls_ctr_drbg_random, &s_drbg);
    mbedtls_ssl_conf_ciphersuites(&s_conf, k_suites);
    mbedtls_ssl_conf_min_version(&s_conf, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3);
    mbedtls_ssl_conf_max_version(&s_conf, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3);
    s_global_ok = true;
    return true;
}

bool tls_start(Network *n, const char *server_name)
{
    uint32_t t0, flags;
    int r;

    if (!global_init()) return false;
    tls_stop();
    s_sock = n->my_socket;
    mbedtls_ssl_init(&s_ssl);
    if (mbedtls_ssl_setup(&s_ssl, &s_conf) != 0 || mbedtls_ssl_set_hostname(&s_ssl, server_name) != 0) {
        mbedtls_ssl_free(&s_ssl);
        return false;
    }
    mbedtls_ssl_set_bio(&s_ssl, NULL, bio_send, bio_recv, NULL);

    t0 = HAL_GetTick();
    while ((r = mbedtls_ssl_handshake(&s_ssl)) != 0) {
        if (r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE) break;
        if ((uint32_t)(HAL_GetTick() - t0) >= HANDSHAKE_TIMEOUT_MS) { r = MBEDTLS_ERR_SSL_TIMEOUT; break; }
        bio_watchdog_kick();                   /* still making progress */
    }
    if (r != 0) {
        flags = mbedtls_ssl_get_verify_result(&s_ssl);
        bio_log("TLS handshake failed: -0x%04X%s\r\n", -r,
                (flags != 0u && flags != (uint32_t)-1) ? " (server certificate not trusted)" : "");
        mbedtls_ssl_free(&s_ssl);
        return false;
    }
    bio_log("TLS: %s, %s, %lu ms\r\n", mbedtls_ssl_get_version(&s_ssl),
            mbedtls_ssl_get_ciphersuite(&s_ssl), (unsigned long)(HAL_GetTick() - t0));
    s_active = true;
    n->mqttread = tls_read;
    n->mqttwrite = tls_write;
    n->disconnect = tls_disconnect;
    return true;
}

void tls_stop(void)
{
    if (s_active) {
        (void)mbedtls_ssl_close_notify(&s_ssl);
        mbedtls_ssl_free(&s_ssl);
        s_active = false;
    }
}
