/*
 * Minimal HTTP server on W5500 socket 3, one connection at a time.
 * Collects one request, lets web_config.c build the reply, sends it and
 * closes the connection. Called from net_poll() once the board has an IP.
 */
#include <string.h>
#include "main.h"
#include "app_config.h"
#include "socket.h"
#include "web_config.h"
#include "http_w5500.h"

#define SOCK_HTTP        3
#define REQ_TIMEOUT_MS   5000u
#define TX_CHUNK         2048u

static char     s_req[1536];
static size_t   s_len;
static uint32_t s_t_conn;
static bool     s_active;
static char     s_resp[6144];

static void respond_and_close(int n)
{
    size_t off = 0;

    if (n > 0) {
        while (off < (size_t)n) {
            size_t chunk = (size_t)n - off;
            int32_t sent;
            if (chunk > TX_CHUNK) chunk = TX_CHUNK;
            sent = send(SOCK_HTTP, (uint8_t *)&s_resp[off], (uint16_t)chunk);
            if (sent <= 0) break;
            off += (size_t)sent;
        }
    }
    disconnect(SOCK_HTTP);
    s_active = false;
    s_len = 0;
}

void http_poll(void)
{
    switch (getSn_SR(SOCK_HTTP)) {
    case SOCK_CLOSED:
        s_active = false;
        s_len = 0;
        (void)socket(SOCK_HTTP, Sn_MR_TCP, APP_WEB_PORT, 0);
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
            respond_and_close(web_handle(s_req, s_len, s_resp, sizeof s_resp));
        } else if (c < 0 || (uint32_t)(HAL_GetTick() - s_t_conn) >= REQ_TIMEOUT_MS) {
            respond_and_close(0);              /* bad or too slow: just close */
        }
        break;
    }
    case SOCK_CLOSE_WAIT:
        disconnect(SOCK_HTTP);
        s_active = false;
        break;
    default:                                   /* LISTEN, SYNRECV, closing states */
        break;
    }
}
