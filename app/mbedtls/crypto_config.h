/*
 * TF-PSA-Crypto configuration for Eco-Connect Gateway (STM32F411RE, 512 KB flash / 128 KB RAM).
 * Mbed TLS 4.1 LTS (3.6 LTS is supported only until March 2027; its mbedtls_config.h style does
 * not apply to 4.x, which configures crypto through PSA_WANT_* in this file).
 *
 * Stage 1 (this file): what signed OTA needs and nothing else
 *   - SHA-256 over the downloaded image
 *   - ECDSA P-256 *verify* with a public key compiled into the firmware
 * No TLS, no AES, no key generation, no signing, no key storage, no file system.
 *
 * Selected with  -DTF_PSA_CRYPTO_CONFIG_FILE='"crypto_config.h"'  and  -Iapp/mbedtls.
 * Never edit files inside third_party/mbedtls/.
 */
#ifndef ECO_CRYPTO_CONFIG_H
#define ECO_CRYPTO_CONFIG_H

/* ---- what the PSA API offers ------------------------------------------------------ */
#define PSA_WANT_ALG_SHA_256                       1
#define PSA_WANT_ALG_ECDSA                         1
#define PSA_WANT_KEY_TYPE_ECC_PUBLIC_KEY           1
#define PSA_WANT_ECC_SECP_R1_256                   1

/* ---- platform --------------------------------------------------------------------- */
#define MBEDTLS_PSA_CRYPTO_C
#define MBEDTLS_PLATFORM_C

/* All mbedTLS allocations come from one static buffer that we hand over at start-up
 * (mbedtls_memory_buffer_alloc_init). Nothing touches the FreeRTOS heap, so it cannot be
 * fragmented, and mbedtls_memory_buffer_alloc_max_get() reports the real peak. */
#define MBEDTLS_PLATFORM_MEMORY
#define MBEDTLS_MEMORY_BUFFER_ALLOC_C

/* The F411 has no hardware RNG. Verify never draws random numbers, so the random source is
 * supplied by us (app/mbedtls/eco_psa_random.c) and refuses to deliver any: nothing here
 * can ever be mistaken for a secure generator. Stage 2 (TLS) replaces it. */
#define MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG

#endif /* ECO_CRYPTO_CONFIG_H */
