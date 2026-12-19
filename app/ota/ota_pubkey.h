/* OTA public key placeholder (ECDSA P-256 uncompressed point, 65 bytes).
 * All zeros is not a valid point: a firmware built with OTA_VERIFY=signed and this file
 * rejects every image ("crypto error"), i.e. it fails closed.
 * Make your own key pair and overwrite this file:
 *     python3 tools/ota_sign.py keygen ~/keys/eco-ota-private.pem
 * The private key never goes into the repository. */
#ifndef OTA_PUBKEY_H
#define OTA_PUBKEY_H

#include <stdint.h>

static const uint8_t OTA_PUBKEY[65] = { 0 };

#endif /* OTA_PUBKEY_H */
