#include <string.h>

#include "app_config.h"
#include "mbedtls/memory_buffer_alloc.h"
#include "ota_auth_psa.h"

/* Every allocation of the crypto library comes from this one buffer (crypto_config.h):
 * the FreeRTOS heap is never touched, so it cannot fragment, and the size is a link-time fact.
 * Measured on a 64-bit host (tests/test_ota_auth.c): verify fails with 8192 bytes and works
 * from ~8.7 KB; the default is 12 KB. 32-bit structures are smaller, but the Cortex-M figure
 * is not measured yet. Mbed TLS's own "peak" counter reads lower than the real need
 * (block headers, alignment): size the pool by testing, not by that counter. */
static uint8_t pool[OTA_CRYPTO_POOL_BYTES] __attribute__((aligned(8)));
static bool lib_ready;

#define SHA256_LEN  32U
#define SIG_ALG     PSA_ALG_ECDSA(PSA_ALG_SHA_256)

/* Entropy: the F411 has no TRNG and verification needs no random numbers. The library is built
 * with an external random source (crypto_config.h); this one delivers nothing, so key
 * generation, signing and TLS fail loudly instead of running on a weak generator. */
psa_status_t mbedtls_psa_external_get_random(mbedtls_psa_external_random_context_t *context,
                                             uint8_t *output, size_t output_size,
                                             size_t *output_length)
{
    (void)context;
    (void)output;
    (void)output_size;
    *output_length = 0U;
    return PSA_ERROR_INSUFFICIENT_ENTROPY;
}

static ota_auth_status_t begin(void *ctx)
{
    ota_auth_psa_t *a = ctx;
    if (a->hashing) {
        psa_hash_abort(&a->op);
    }
    a->op = (psa_hash_operation_t)PSA_HASH_OPERATION_INIT;
    if (psa_hash_setup(&a->op, PSA_ALG_SHA_256) != PSA_SUCCESS) {
        return OTA_AUTH_ERROR;
    }
    a->hashing = true;
    return OTA_AUTH_OK;
}

static ota_auth_status_t update(void *ctx, const uint8_t *data, size_t len)
{
    ota_auth_psa_t *a = ctx;
    if (!a->hashing || psa_hash_update(&a->op, data, len) != PSA_SUCCESS) {
        psa_hash_abort(&a->op);
        a->hashing = false;
        return OTA_AUTH_ERROR;
    }
    return OTA_AUTH_OK;
}

static void abort_hash(void *ctx)
{
    ota_auth_psa_t *a = ctx;
    if (a->hashing) {
        psa_hash_abort(&a->op);
        a->hashing = false;
    }
}

static ota_auth_status_t end(void *ctx, const uint8_t sig[OTA_SIG_LEN])
{
    ota_auth_psa_t *a = ctx;
    uint8_t digest[SHA256_LEN];
    size_t dlen = 0U;

    if (!a->hashing) {
        return OTA_AUTH_ERROR;
    }
    psa_status_t st = psa_hash_finish(&a->op, digest, sizeof digest, &dlen);
    a->hashing = false;
    if (st != PSA_SUCCESS || dlen != SHA256_LEN) {
        psa_hash_abort(&a->op);
        return OTA_AUTH_ERROR;
    }

    psa_key_attributes_t at = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&at, PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&at, 256U);
    psa_set_key_usage_flags(&at, PSA_KEY_USAGE_VERIFY_HASH);
    psa_set_key_algorithm(&at, SIG_ALG);

    mbedtls_svc_key_id_t key = MBEDTLS_SVC_KEY_ID_INIT;
    if (psa_import_key(&at, a->pubkey, OTA_PUBKEY_LEN, &key) != PSA_SUCCESS) {
        return OTA_AUTH_ERROR;                    /* bad key: fail closed */
    }
    st = psa_verify_hash(key, SIG_ALG, digest, sizeof digest, sig, OTA_SIG_LEN);
    (void)psa_destroy_key(key);

    if (st == PSA_SUCCESS) {
        return OTA_AUTH_OK;
    }
    return (st == PSA_ERROR_INVALID_SIGNATURE) ? OTA_AUTH_BAD_SIGNATURE : OTA_AUTH_ERROR;
}

bool ota_auth_psa_init(ota_auth_t *out, ota_auth_psa_t *ctx, const uint8_t pubkey[OTA_PUBKEY_LEN])
{
    if (!lib_ready) {
        mbedtls_memory_buffer_alloc_init(pool, sizeof pool);
        if (psa_crypto_init() != PSA_SUCCESS) {
            return false;
        }
        lib_ready = true;
    }
    memset(ctx, 0, sizeof *ctx);
    ctx->pubkey = pubkey;
    out->name = "ecdsa-p256-sha256";
    out->begin = begin;
    out->update = update;
    out->end = end;
    out->abort = abort_hash;
    out->ctx = ctx;
    return true;
}
