/*
 * mbedTLS 2.16 configuration for FAM-GW: TLS 1.2 client only, one cipher suite
 * (ECDHE-ECDSA-AES128-GCM-SHA256, curve P-256), server certificate checked
 * against the built-in CA. Selected with the project define
 * MBEDTLS_CONFIG_FILE=<mbedtls_config_fam.h>.
 */
#ifndef MBEDTLS_CONFIG_FAM_H
#define MBEDTLS_CONFIG_FAM_H

/* System */
#define MBEDTLS_HAVE_ASM
#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_ENTROPY_HARDWARE_ALT          /* STM32 RNG: port/entropy_stm32.c */
#define MBEDTLS_PLATFORM_C
#define MBEDTLS_PLATFORM_MEMORY               /* static heap, see tls_w5500.c */
#define MBEDTLS_MEMORY_BUFFER_ALLOC_C
/* No MBEDTLS_HAVE_TIME_DATE: certificate dates are not checked, the board may
   not know the time yet when it connects. The private CA is the trust anchor. */

/* TLS 1.2 client */
#define MBEDTLS_SSL_CLI_C
#define MBEDTLS_SSL_TLS_C
#define MBEDTLS_SSL_PROTO_TLS1_2
#define MBEDTLS_SSL_SERVER_NAME_INDICATION
#define MBEDTLS_KEY_EXCHANGE_ECDHE_ECDSA_ENABLED
#define MBEDTLS_SSL_CIPHERSUITES MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256
#define MBEDTLS_SSL_IN_CONTENT_LEN   8192     /* server records (firmware chunks are 1 KB) */
#define MBEDTLS_SSL_OUT_CONTENT_LEN  2048     /* our MQTT packets are small */

/* Crypto */
#define MBEDTLS_AES_C
#define MBEDTLS_AES_ROM_TABLES
#define MBEDTLS_GCM_C
#define MBEDTLS_CIPHER_C
#define MBEDTLS_CTR_DRBG_C
#define MBEDTLS_ENTROPY_C
#define MBEDTLS_ENTROPY_FORCE_SHA256
#define MBEDTLS_MD_C
#define MBEDTLS_SHA256_C
#define MBEDTLS_BIGNUM_C
#define MBEDTLS_ECP_C
#define MBEDTLS_ECP_DP_SECP256R1_ENABLED
#define MBEDTLS_ECP_NIST_OPTIM
#define MBEDTLS_ECP_WINDOW_SIZE        2
#define MBEDTLS_ECP_FIXED_POINT_OPTIM  0
#define MBEDTLS_ECDH_C
#define MBEDTLS_ECDSA_C
#define MBEDTLS_ASN1_PARSE_C
#define MBEDTLS_ASN1_WRITE_C
#define MBEDTLS_OID_C
#define MBEDTLS_PK_C
#define MBEDTLS_PK_PARSE_C
#define MBEDTLS_X509_USE_C
#define MBEDTLS_X509_CRT_PARSE_C
#define MBEDTLS_PEM_PARSE_C
#define MBEDTLS_BASE64_C

#include "mbedtls/check_config.h"

#endif /* MBEDTLS_CONFIG_FAM_H */
