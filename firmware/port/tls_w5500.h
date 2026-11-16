/*
 * TLS 1.2 over a W5500 TCP socket (mbedTLS), used under the MQTT client.
 */
#ifndef TLS_W5500_H
#define TLS_W5500_H

#include <stdbool.h>
#include <stdint.h>
#include "mqtt_interface.h"

/* After the TCP connection on n->my_socket is established: handshake,
 * verify the server certificate (built-in CA + name), and switch the
 * Network's read/write functions to TLS. Returns false on any failure. */
bool tls_start(Network *n, const char *server_name);

/* Close the TLS session (if any). Safe to call at any time. */
void tls_stop(void);

#endif /* TLS_W5500_H */
