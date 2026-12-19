/*
 * OTA authentication backend on Mbed TLS 4.1 (PSA Crypto API): SHA-256 over the payload,
 * ECDSA P-256 verify with a public key compiled into the firmware.
 *
 * Only built when the image check is signed (make DEMO=ota OTA_VERIFY=signed); the crypto
 * sources are vendored in third_party/mbedtls/ and configured by app/mbedtls/crypto_config.h.
 *
 * Not thread-safe: Mbed TLS is built without MBEDTLS_THREADING_C, so one task (the OTA task)
 * may use it. A second user (TLS, stage 2) needs a mutex or its own instance first.
 */
#ifndef OTA_AUTH_PSA_H
#define OTA_AUTH_PSA_H

#include <stdbool.h>
#include <stdint.h>

#include "psa/crypto.h"
#include "ota_auth.h"

#define OTA_PUBKEY_LEN  65U    /* uncompressed P-256 point: 0x04 || X (32) || Y (32) */

typedef struct {
    psa_hash_operation_t op;
    bool                 hashing;
    const uint8_t       *pubkey;     /* OTA_PUBKEY_LEN bytes, must outlive this object */
} ota_auth_psa_t;

/* Starts the crypto library on first use and fills the table. false: library did not start.
 * An invalid key is not detected here: verification then reports OTA_AUTH_ERROR (fails closed). */
bool ota_auth_psa_init(ota_auth_t *out, ota_auth_psa_t *ctx, const uint8_t pubkey[OTA_PUBKEY_LEN]);

#endif /* OTA_AUTH_PSA_H */
