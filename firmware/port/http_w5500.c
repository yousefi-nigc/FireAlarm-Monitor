/*
 * Minimal HTTP server on W5500 socket 3, one connection at a time.
 * Collects one request, lets web_config.c build the reply, sends it and
 * closes the connection. Called from net_poll() once the board has an IP.
 *
 * The socket is in non-blocking mode and every wait has a deadline: the
 * library's blocking send()/disconnect() wait for the browser (window space,
 * its FIN) with no time limit, which stalled the main loop until the
 * watchdog reset the board ("main loop stuck ... in: web page").
 */
#include <string.h>
#include "main.h"
#include "app_config.h"
#include "socket.h"
#include "web_config.h"
#include "board_io.h"
#include "http_w5500.h"

#define SOCK_HTTP        3
#define REQ_TIMEOUT_MS   5000u     /* whole request must arrive within this */
#define SEND_TIMEOUT_MS  1500u     /* whole reply must be accepted within this */
#define CLOSE_TIMEOUT_MS 1000u     /* browser gets this long to finish closing */
#define TX_CHUNK         2048u

static char     s_req[1536];
static size_t   s_len;
static uint32_t s_t_conn, s_t_close;
static bool     s_active, s_closing;
static char     s_resp[6144];

/* One debug line per request: "web: POST /save (812 bytes) -> 400". */
static void log_request(int n)
{
    size_t i = 0;
    char code[9] = "no reply";
    char line[48];

    while (i < sizeof line - 1u && i < s_len && s_req[i] != '\r' && s_req[i] != '\n') {
        char ch = s_req[i];
        line[i] = (ch >= 32 && ch < 127) ? ch : '?';
        i++;
    }
    line[i] = '\0';
    if (i > 9u && strncmp(&line[i - 9u], " HTTP/1.1", 9) == 0) {
        line[i - 9u] = '\0';                   /* drop the protocol */
    }
    if (n > 12 && strncmp(s_resp, "HTTP/1.", 7) == 0) {
        memcpy(code, &s_resp[9], 3);           /* "HTTP/1.1 200 OK" -> "200" */
        code[3] = '\0';
    }
    bio_log("web: %s (%u bytes) -> %s\r\n", line, (unsigned)s_len, code);
}

static void open_listen_socket(void)
{
    uint8_t mode = SOCK_IO_NONBLOCK;

    s_active = false;
    s_closing = false;
    s_len = 0;
    s_req[0] = '\0';
    if (socket(SOCK_HTTP, Sn_MR_TCP, APP_WEB_PORT, 0) == SOCK_HTTP) {
        (void)ctlsocket(SOCK_HTTP, CS_SET_IOMODE, &mode);
    }
}

/* Start a graceful close; http_poll() forces it after CLOSE_TIMEOUT_MS. */
static void start_close(void)
{
    (void)disconnect(SOCK_HTTP);               /* non-blocking: returns at once */
    s_active = false;
    s_len = 0;
    s_req[0] = '\0';                          /* never parse the old request again */
    s_closing = true;
    s_t_close = HAL_GetTick();
}

static void respond_and_close(int n)
{
    size_t off = 0;
    uint32_t t0 = HAL_GetTick();

    while (n > 0 && off < (size_t)n) {
        size_t chunk = (size_t)n - off;
        int32_t sent;
        if (chunk > TX_CHUNK) chunk = TX_CHUNK;
        sent = send(SOCK_HTTP, (uint8_t *)&s_resp[off], (uint16_t)chunk);
        if (sent > 0) {
            off += (size_t)sent;
        } else if (sent != SOCK_BUSY || (uint32_t)(HAL_GetTick() - t0) >= SEND_TIMEOUT_MS) {
            break;                             /* error, or browser too slow */
        }
    }
    /* let the last chunk go out before the FIN, but not forever */
    while (n > 0 && getSn_SR(SOCK_HTTP) == SOCK_ESTABLISHED
           && getSn_TX_FSR(SOCK_HTTP) != getSn_TxMAX(SOCK_HTTP)
           && (uint32_t)(HAL_GetTick() - t0) < SEND_TIMEOUT_MS) {
    }
    start_close();
}

void http_poll(void)
{
    uint8_t sr = getSn_SR(SOCK_HTTP);

    if (s_closing && sr != SOCK_CLOSED) {
        if ((uint32_t)(HAL_GetTick() - s_t_close) >= CLOSE_TIMEOUT_MS) {
            (void)close(SOCK_HTTP);            /* browser did not finish: drop it */
            s_closing = false;
        }
        return;
    }
    switch (sr) {
    case SOCK_CLOSED:
        open_listen_socket();
        break;
    case SOCK_INIT:
        (void)listen(SOCK_HTTP);
        break;
    case SOCK_ESTABLISHED: {
        uint16_t avail;
        int c;
        if (!s_active) {                       /* new connection */
            s_active = true;
            s_len = 0;
            s_req[0] = '\0';
            s_t_conn = HAL_GetTick();
            if (getSn_IR(SOCK_HTTP) & Sn_IR_CON) setSn_IR(SOCK_HTTP, Sn_IR_CON);
        }
        avail = getSn_RX_RSR(SOCK_HTTP);
        if (avail > 0u) {
            size_t room = sizeof s_req - 1u - s_len;
            int32_t n;
            if (avail > room) avail = (uint16_t)room;
            n = (avail > 0u) ? recv(SOCK_HTTP, (uint8_t *)&s_req[s_len], avail) : 0;
            if (n > 0) s_len += (size_t)n;
            s_req[s_len] = '\0';
        }
        c = web_request_complete(s_req, s_len);
        if (c > 0) {
            int n = web_handle(s_req, s_len, s_resp, sizeof s_resp);
            log_request(n);
            respond_and_close(n);
        } else if (c < 0 || (uint32_t)(HAL_GetTick() - s_t_conn) >= REQ_TIMEOUT_MS) {
            bio_log("web: %s request (%u bytes), closed without reply\r\n",
                    c < 0 ? "unusable" : "incomplete", (unsigned)s_len);
            respond_and_close(0);              /* bad or too slow: just close */
        }
        break;
    }
    case SOCK_CLOSE_WAIT:                      /* browser closed first */
        start_close();
        break;
    default:                                   /* LISTEN, SYNRECV, closing states */
        break;
    }
}
