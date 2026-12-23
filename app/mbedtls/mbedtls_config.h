/*
 * UNUSED (2026-12-23): no build includes this file. It targets the Mbed TLS 3.6 config
 * scheme, and OTA_VERIFY_SHA256 no longer exists. The live config is crypto_config.h
 * (Mbed TLS 4.1.2 / TF-PSA-Crypto); see README.md in this folder. Kept for history.
 *
 * mbedTLS configuration for Eco-Connect Gateway (STM32F411RE, 512 KB flash / 128 KB RAM).
 *
 * Phase 1 (current): SHA-256 ONLY (no heap, no OS, no TRNG, no RTC, no TLS).
 *   - Supports OTA image integrity verification (OTA_VERIFY_SHA256 in app/config/app_config.h)
 *     and host unit tests against NIST/Python hashlib.sha256 vectors.
 *   - Phase 2 blocks (commented out below) show what to enable next when stepping up to
 *     TLS 1.2 over lwIP netconn (DEMO=mqtts).
 *
 * Pass -DMBEDTLS_CONFIG_FILE='"mbedtls_config.h"' and -Iapp/mbedtls when compiling mbedTLS.
 * Never edit files inside third_party/mbedtls/.
 */
#ifndef ECO_MBEDTLS_CONFIG_H
#define ECO_MBEDTLS_CONFIG_H

/* ------------------------------------------------------------------ Platform */
#define MBEDTLS_PLATFORM_C
#define MBEDTLS_PLATFORM_MEMORY           /* allows plugging custom allocator if enabled */
#define MBEDTLS_NO_PLATFORM_ENTROPY       /* STM32F411RE has no /dev/urandom or OS entropy */

/* No POSIX filesystem, sockets, or wall-clock RTC on bare FreeRTOS/lwIP */
/* #define MBEDTLS_FS_IO */
/* #define MBEDTLS_NET_C */
/* #define MBEDTLS_HAVE_TIME */
/* #define MBEDTLS_HAVE_TIME_DATE */

/* Small-footprint optimization (slower unrolled loops, smaller flash) */
#define MBEDTLS_SHA256_SMALLER

/* ------------------------------------------------------------------ Phase 1: SHA-256 */
#define MBEDTLS_MD_C
#define MBEDTLS_SHA256_C

/* ------------------------------------------------------------------ Phase 1B (optional): Static allocator
 * Uncomment when enabling modules that call mbedtls_calloc()/mbedtls_free() (e.g. X.509/TLS),
 * so mbedTLS allocates from a fixed static buffer instead of fragmenting heap_4.
 */
/* #define MBEDTLS_MEMORY_BUFFER_ALLOC_C */

/* ------------------------------------------------------------------ Phase 2 (future): TLS 1.2 over netconn
 * Step 2A — TLS-PSK (smallest TLS handshake, no X.509 cert parsing):
 *   #define MBEDTLS_ENTROPY_C
 *   #define MBEDTLS_ENTROPY_HARDWARE_ALT   // supply mbedtls_hardware_poll() (lab/demo only on F411!)
 *   #define MBEDTLS_CTR_DRBG_C
 *   #define MBEDTLS_CIPHER_C
 *   #define MBEDTLS_AES_C
 *   #define MBEDTLS_AES_ROM_TABLES
 *   #define MBEDTLS_GCM_C
 *   #define MBEDTLS_SSL_TLS_C
 *   #define MBEDTLS_SSL_CLI_C
 *   #define MBEDTLS_SSL_PROTO_TLS1_2
 *   #define MBEDTLS_KEY_EXCHANGE_PSK_ENABLED
 *   #define MBEDTLS_SSL_IN_CONTENT_LEN   2048
 *   #define MBEDTLS_SSL_OUT_CONTENT_LEN  1024
 *
 * Step 2B — TLS 1.2 ECDHE-ECDSA + X.509 CA verification (port 8883):
 *   #define MBEDTLS_BIGNUM_C
 *   #define MBEDTLS_ECP_C
 *   #define MBEDTLS_ECP_DP_SECP256R1_ENABLED
 *   #define MBEDTLS_ECDH_C
 *   #define MBEDTLS_ECDSA_C
 *   #define MBEDTLS_PK_C
 *   #define MBEDTLS_PK_PARSE_C
 *   #define MBEDTLS_ASN1_PARSE_C
 *   #define MBEDTLS_ASN1_WRITE_C
 *   #define MBEDTLS_OID_C
 *   #define MBEDTLS_X509_USE_C
 *   #define MBEDTLS_X509_CRT_PARSE_C
 *   #define MBEDTLS_KEY_EXCHANGE_ECDHE_ECDSA_ENABLED
 */

#endif /* ECO_MBEDTLS_CONFIG_H */
