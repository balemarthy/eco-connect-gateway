/*
 * OTA image authentication interface (Virtual API: a table of function pointers + context).
 *
 * CRC32 only proves the image was not damaged on the way. It says nothing about WHO made it:
 * anyone who can reach the server can send an image and a matching CRC. This interface adds
 * authenticity: the image must carry a digital signature made with a private key that never
 * leaves the build machine; the firmware only holds the matching public key.
 *
 * Image format (OTA_VERIFY=signed):
 *
 *   | payload (firmware, N bytes)              | signature (OTA_SIG_LEN = 64 bytes) |
 *                                                 r || s, big-endian, ECDSA P-256 over SHA-256(payload)
 *
 * The whole file (payload + signature) is what the server sends and what the CRC32 covers.
 * The state machine feeds the payload to begin()/update() and the trailer to end().
 * The state machine knows nothing about the crypto library: the PSA/mbedTLS backend is
 * ota_auth_psa.c, tests may plug in a fake.
 */
#ifndef OTA_AUTH_H
#define OTA_AUTH_H

#include <stddef.h>
#include <stdint.h>

#define OTA_SIG_LEN  64U       /* raw ECDSA P-256 signature: r (32) || s (32) */

typedef enum {
    OTA_AUTH_OK = 0,
    OTA_AUTH_BAD_SIGNATURE,    /* well-formed, but not made by our key / not for this payload */
    OTA_AUTH_ERROR             /* crypto library or key problem: nothing can be concluded */
} ota_auth_status_t;

typedef struct {
    const char *name;
    ota_auth_status_t (*begin)(void *ctx);                                   /* start hashing */
    ota_auth_status_t (*update)(void *ctx, const uint8_t *data, size_t len); /* payload bytes, in order */
    ota_auth_status_t (*end)(void *ctx, const uint8_t sig[OTA_SIG_LEN]);     /* finish hash, check signature */
    void (*abort)(void *ctx);                                                /* drop a hash in progress */
    void *ctx;
} ota_auth_t;

#endif /* OTA_AUTH_H */
