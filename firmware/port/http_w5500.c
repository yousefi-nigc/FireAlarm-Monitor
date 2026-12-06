/*
 * Minimal HTTP server on W5500 sockets 3..5: up to three connections at once.
 * Each collects one request, lets web_config.c build the reply, sends it and
 * closes. Called from net_poll() once the board has an IP.
 *
 * Why three: browsers open spare connections in advance and may send nothing
 * on them for seconds. With a single socket such an idle connection held the
 * port, so the real request (e.g. the settings form) was refused or late.
 *
 * Sockets are non-blocking and every wait has a deadline: the library's
 * blocking send()/disconnect() wait for the browser (window space, its FIN)
 * with no time limit, which stalled the main loop until the watchdog reset
 * the board ("main loop stuck ... in: web page").
 */
#include <string.h>
#include "main.h"
#include "app_config.h"
#include "socket.h"
#include "web_config.h"
#include "board_io.h"
#include "http_w5500.h"

#define HTTP_FIRST_SOCK  3
#define HTTP_SOCKS       3          /* sockets 3, 4, 5 */
#define REQ_TIMEOUT_MS   5000u      /* whole request must arrive within this */
#define SEND_TIMEOUT_MS  1500u      /* whole reply must be accepted within this */
#define CLOSE_TIMEOUT_MS 1000u      /* browser gets this long to finish closing */
#define TX_CHUNK         2048u

typedef struct {
    char     req[4608];                  /* headers + a pasted CA certificate (web_config.c) */
    size_t   len;
    uint32_t t_conn, t_close;
    bool     active, closing;
} http_conn_t;

static http_conn_t s_conn[HTTP_SOCKS];
static char        s_resp[7168];        /* shared: replies are built and sent one at a time */

static void reset_conn(http_conn_t *c)
{
    c->active = false;
    c->len = 0;
    c->req[0] = '\0';                    /* never parse an old request again */
}

/* One debug line per request: "web: POST /save (812 bytes) -> 200". */
static void log_request(const http_conn_t *c, int n)
{
    size_t i = 0;
    char code[9] = "no reply";
    char line[48];

    while (i < sizeof line - 1u && i < c->len && c->req[i] != '\r' && c->req[i] != '\n') {
        char ch = c->req[i];
        line[i] = (ch >= 32 && ch < 127) ? ch : '?';
        i++;
    }
    line[i] = '\0';
    if (i > 9u && strncmp(&line[i - 9u], " HTTP/1.1", 9) == 0) {
        line[i - 9u] = '\0';             /* drop the protocol */
    }
    if (n > 12 && strncmp(s_resp, "HTTP/1.", 7) == 0) {
        memcpy(code, &s_resp[9], 3);     /* "HTTP/1.1 200 OK" -> "200" */
        code[3] = '\0';
    }
    bio_log("web: %s (%u bytes) -> %s\r\n", line, (unsigned)c->len, code);
}

static void open_listen_socket(uint8_t sn, http_conn_t *c)
{
    uint8_t mode = SOCK_IO_NONBLOCK;

    reset_conn(c);
    c->closing = false;
    if (socket(sn, Sn_MR_TCP, APP_WEB_PORT, 0) == (int8_t)sn) {
        (void)ctlsocket(sn, CS_SET_IOMODE, &mode);
    }
}

/* Start a graceful close; http_poll() forces it after CLOSE_TIMEOUT_MS. */
static void start_close(uint8_t sn, http_conn_t *c)
{
    (void)disconnect(sn);                /* non-blocking: returns at once */
    reset_conn(c);
    c->closing = true;
    c->t_close = HAL_GetTick();
}

static void respond_and_close(uint8_t sn, http_conn_t *c, int n)
{
    size_t off = 0;
    uint32_t t0 = HAL_GetTick();
    int32_t last = 0;
    uint8_t sr_end;

    while (n > 0 && off < (size_t)n) {
        size_t chunk = (size_t)n - off;
        if (chunk > TX_CHUNK) chunk = TX_CHUNK;
        last = send(sn, (uint8_t *)&s_resp[off], (uint16_t)chunk);
        if (last > 0) {
            off += (size_t)last;
        } else if (last != SOCK_BUSY || (uint32_t)(HAL_GetTick() - t0) >= SEND_TIMEOUT_MS) {
            break;                       /* error, or browser too slow */
        }
    }
    /* let the last chunk go out before the FIN, but not forever */
    while (n > 0 && getSn_SR(sn) == SOCK_ESTABLISHED
           && getSn_TX_FSR(sn) != getSn_TxMAX(sn)
           && (uint32_t)(HAL_GetTick() - t0) < SEND_TIMEOUT_MS) {
    }
    sr_end = getSn_SR(sn);
    if (n > 0) {
        bio_log("web:   sent %u of %u bytes in %u ms (last send %ld, socket %u state 0x%02X, free %u of %u)\r\n",
                (unsigned)off, (unsigned)n, (unsigned)(HAL_GetTick() - t0), (long)last, (unsigned)sn,
                (unsigned)sr_end, (unsigned)getSn_TX_FSR(sn), (unsigned)getSn_TxMAX(sn));
    }
    start_close(sn, c);
}

static void poll_one(uint8_t sn, http_conn_t *c)
{
    uint8_t sr = getSn_SR(sn);

    if (c->closing && sr != SOCK_CLOSED) {
        if ((uint32_t)(HAL_GetTick() - c->t_close) >= CLOSE_TIMEOUT_MS) {
            (void)close(sn);             /* browser did not finish: drop it */
            c->closing = false;
        }
        return;
    }
    switch (sr) {
    case SOCK_CLOSED:
        open_listen_socket(sn, c);
        break;
    case SOCK_INIT:
        (void)listen(sn);
        break;
    case SOCK_ESTABLISHED: {
        uint16_t avail;
        int done;
        if (!c->active) {                /* new connection */
            reset_conn(c);
            c->active = true;
            c->t_conn = HAL_GetTick();
            if (getSn_IR(sn) & Sn_IR_CON) setSn_IR(sn, Sn_IR_CON);
        }
        avail = getSn_RX_RSR(sn);
        if (avail > 0u) {
            size_t room = sizeof c->req - 1u - c->len;
            int32_t n;
            if (avail > room) avail = (uint16_t)room;
            n = (avail > 0u) ? recv(sn, (uint8_t *)&c->req[c->len], avail) : 0;
            if (n > 0) c->len += (size_t)n;
            c->req[c->len] = '\0';
        }
        done = web_request_complete(c->req, c->len);
        if (done > 0) {
            int n = web_handle(c->req, c->len, s_resp, sizeof s_resp);
            log_request(c, n);
            respond_and_close(sn, c, n);
        } else if (done < 0 || (uint32_t)(HAL_GetTick() - c->t_conn) >= REQ_TIMEOUT_MS) {
            if (c->len > 0u) {           /* idle spare connections are normal: no log */
                bio_log("web: %s request (%u bytes), closed without reply\r\n",
                        done < 0 ? "unusable" : "incomplete", (unsigned)c->len);
            }
            respond_and_close(sn, c, 0); /* bad or too slow: just close */
        }
        break;
    }
    case SOCK_CLOSE_WAIT:                /* browser closed first */
        start_close(sn, c);
        break;
    default:                             /* LISTEN, SYNRECV, closing states */
        break;
    }
}

void http_poll(void)
{
    unsigned i;

    for (i = 0; i < HTTP_SOCKS; i++) {
        poll_one((uint8_t)(HTTP_FIRST_SOCK + i), &s_conn[i]);
    }
}
