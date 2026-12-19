/*
 * Host tests: signed OTA images.
 *   - the state machine splits "payload | 64-byte signature" correctly (fake verifier, every
 *     size around the 64-byte verify chunk) and reports the right reason for each failure;
 *   - the real backend (ota_auth_psa.c on the vendored Mbed TLS) accepts a genuine ECDSA P-256
 *     signature (made by OpenSSL, tests/ota_vectors.h) and rejects forged / damaged images.
 */
#include <stdint.h>
#include <string.h>

#include "ota_auth_psa.h"
#include "ota_crc32.h"
#include "ota_fsm.h"
#include "ota_storage_ram.h"
#include "ota_vectors.h"
#include "test_util.h"

#define BS    16U
#define CAP   ((uint32_t)(OTA_REASM_MAX_BLOCKS * BS))

static uint8_t         ram_buf[CAP];
static ota_ram_store_t ram;
static ota_storage_t   store;
static uint8_t         img[CAP];

/* Run one whole download of img[0..size) and return the final state. */
static ota_fsm_t run(const ota_auth_t *auth, uint32_t size, uint32_t crc)
{
    ota_fsm_t f;
    ota_storage_ram_init(&store, &ram, ram_buf, (uint32_t)sizeof ram_buf);
    ota_fsm_init(&f, &store, BS, CAP);
    ota_fsm_set_auth(&f, auth);
    (void)ota_fsm_request(&f, crc);
    (void)ota_fsm_begin(&f, size);
    uint32_t n = (size + BS - 1U) / BS;
    for (uint32_t b = 0U; b < n; b++) {
        uint32_t len = (b + 1U < n) ? BS : size - b * BS;
        (void)ota_fsm_block(&f, b, &img[b * BS], len);
    }
    if (f.state == OTA_VERIFYING) {
        (void)ota_fsm_simple(&f, OTA_EV_VERIFY);
    }
    return f;
}

static void fill_payload(uint32_t n)
{
    for (uint32_t i = 0U; i < n; i++) {
        img[i] = (uint8_t)(i * 7U + 3U);
    }
}

/* ------------------------------------------------------------------ fake verifier */
typedef struct {
    uint8_t  seen[CAP];
    uint32_t seen_len;
    uint8_t  sig[OTA_SIG_LEN];
    int      begins, ends, aborts;
    ota_auth_status_t begin_rc, end_rc;
} fake_t;

static ota_auth_status_t fk_begin(void *c)
{
    fake_t *k = c;
    k->begins++;
    k->seen_len = 0U;
    return k->begin_rc;
}
static ota_auth_status_t fk_update(void *c, const uint8_t *d, size_t n)
{
    fake_t *k = c;
    memcpy(&k->seen[k->seen_len], d, n);
    k->seen_len += (uint32_t)n;
    return OTA_AUTH_OK;
}
static ota_auth_status_t fk_end(void *c, const uint8_t s[OTA_SIG_LEN])
{
    fake_t *k = c;
    k->ends++;
    memcpy(k->sig, s, OTA_SIG_LEN);
    return k->end_rc;
}
static void fk_abort(void *c)
{
    ((fake_t *)c)->aborts++;
}

static fake_t fake;
static const ota_auth_t fake_auth = { "fake", fk_begin, fk_update, fk_end, fk_abort, &fake };

static void fake_reset(void)
{
    memset(&fake, 0, sizeof fake);
}

static void test_split_at_every_size(void)
{
    static const uint32_t payloads[] = { 1U, 15U, 16U, 17U, 63U, 64U, 65U, 127U, 128U, 129U, 200U };
    for (unsigned k = 0; k < sizeof payloads / sizeof payloads[0]; k++) {
        uint32_t p = payloads[k];
        uint32_t size = p + OTA_SIG_LEN;
        fill_payload(p);
        for (uint32_t i = 0U; i < OTA_SIG_LEN; i++) {
            img[p + i] = (uint8_t)(0xA0U + i);
        }
        fake_reset();
        ota_fsm_t f = run(&fake_auth, size, ota_crc32(img, size));
        CHECK_EQ_INT(f.state, OTA_READY);
        CHECK_EQ_INT(fake.seen_len, p);                     /* exactly the payload was hashed */
        CHECK(memcmp(fake.seen, img, p) == 0);
        CHECK(memcmp(fake.sig, &img[p], OTA_SIG_LEN) == 0); /* exactly the trailer was the signature */
        CHECK_EQ_INT(fake.begins, 1);
        CHECK_EQ_INT(fake.ends, 1);
    }
}

static void test_failure_reasons(void)
{
    fill_payload(100U);
    uint32_t size = 100U + OTA_SIG_LEN;
    uint32_t crc = ota_crc32(img, size);

    fake_reset();
    fake.end_rc = OTA_AUTH_BAD_SIGNATURE;
    ota_fsm_t f = run(&fake_auth, size, crc);
    CHECK_EQ_INT(f.state, OTA_FAILED);
    CHECK_EQ_INT(f.reason, OTA_R_SIG_INVALID);
    CHECK_EQ_STR(ota_reason_name(f.reason), "signature invalid");

    fake_reset();
    fake.end_rc = OTA_AUTH_ERROR;
    f = run(&fake_auth, size, crc);
    CHECK_EQ_INT(f.reason, OTA_R_CRYPTO);

    fake_reset();
    fake.begin_rc = OTA_AUTH_ERROR;
    f = run(&fake_auth, size, crc);
    CHECK_EQ_INT(f.reason, OTA_R_CRYPTO);
    CHECK_EQ_INT(fake.ends, 0);

    /* CRC is checked first: a damaged image is reported as damaged, the verifier is dropped */
    fake_reset();
    f = run(&fake_auth, size, crc ^ 1U);
    CHECK_EQ_INT(f.reason, OTA_R_CRC_MISMATCH);
    CHECK_EQ_INT(fake.ends, 0);
    CHECK_EQ_INT(fake.aborts, 1);

    /* too short to hold a signature: 64 bytes or fewer */
    for (uint32_t s = 1U; s <= OTA_SIG_LEN; s += 21U) {
        fake_reset();
        f = run(&fake_auth, s, ota_crc32(img, s));
        CHECK_EQ_INT(f.reason, OTA_R_SIG_MISSING);
        CHECK_EQ_INT(fake.begins, 0);
    }
    fake_reset();
    f = run(&fake_auth, OTA_SIG_LEN, ota_crc32(img, OTA_SIG_LEN));
    CHECK_EQ_INT(f.reason, OTA_R_SIG_MISSING);
    CHECK_EQ_STR(ota_reason_name(f.reason), "signature missing");

    /* without a verifier the old behaviour is unchanged */
    f = run(NULL, size, crc);
    CHECK_EQ_INT(f.state, OTA_READY);
}

/* ------------------------------------------------------------------ real crypto */
static ota_auth_t     real;
static ota_auth_psa_t real_ctx;

static void make_signed_image(void)
{
    fill_payload(200U);
    memcpy(&img[200], vec_sig, OTA_SIG_LEN);
}

static void test_genuine_signature(void)
{
    CHECK(ota_auth_psa_init(&real, &real_ctx, vec_pub));
    make_signed_image();
    uint32_t size = 200U + OTA_SIG_LEN;
    ota_fsm_t f = run(&real, size, ota_crc32(img, size));
    CHECK_EQ_INT(f.state, OTA_READY);
    CHECK_EQ_INT(f.reason, OTA_R_NONE);

    /* the same backend object is reusable, twice in a row */
    f = run(&real, size, ota_crc32(img, size));
    CHECK_EQ_INT(f.state, OTA_READY);
}

static void test_forgeries(void)
{
    uint32_t size = 200U + OTA_SIG_LEN;
    CHECK(ota_auth_psa_init(&real, &real_ctx, vec_pub));

    /* firmware changed after signing; the attacker fixes the CRC, so only the signature catches it */
    make_signed_image();
    img[100] ^= 0x01U;
    ota_fsm_t f = run(&real, size, ota_crc32(img, size));
    CHECK_EQ_INT(f.state, OTA_FAILED);
    CHECK_EQ_INT(f.reason, OTA_R_SIG_INVALID);

    /* one bit of the signature flipped (r part, then s part) */
    make_signed_image();
    img[200 + 3] ^= 0x80U;
    f = run(&real, size, ota_crc32(img, size));
    CHECK_EQ_INT(f.reason, OTA_R_SIG_INVALID);
    make_signed_image();
    img[200 + 40] ^= 0x01U;
    f = run(&real, size, ota_crc32(img, size));
    CHECK_EQ_INT(f.reason, OTA_R_SIG_INVALID);

    /* payload shortened by one byte (signature slides): not the signed data any more */
    make_signed_image();
    memmove(&img[199], &img[200], OTA_SIG_LEN);
    f = run(&real, size - 1U, ota_crc32(img, size - 1U));
    CHECK_EQ_INT(f.reason, OTA_R_SIG_INVALID);

    /* all-zero signature, and an unsigned image that merely ends in 64 arbitrary bytes */
    make_signed_image();
    memset(&img[200], 0, OTA_SIG_LEN);
    f = run(&real, size, ota_crc32(img, size));
    CHECK_EQ_INT(f.reason, OTA_R_SIG_INVALID);

    /* a key that is not ours: genuine image, wrong public key -> rejected, not an error */
    static const uint8_t other[OTA_PUBKEY_LEN] = {
        0x04,
        0x6b,0x17,0xd1,0xf2,0xe1,0x2c,0x42,0x47,0xf8,0xbc,0xe6,0xe5,0x63,0xa4,0x40,0xf2,
        0x77,0x03,0x7d,0x81,0x2d,0xeb,0x33,0xa0,0xf4,0xa1,0x39,0x45,0xd8,0x98,0xc2,0x96,
        0x4f,0xe3,0x42,0xe2,0xfe,0x1a,0x7f,0x9b,0x8e,0xe7,0xeb,0x4a,0x7c,0x0f,0x9e,0x16,
        0x2b,0xce,0x33,0x57,0x6b,0x31,0x5e,0xce,0xcb,0xb6,0x40,0x68,0x37,0xbf,0x51,0xf5 };
    CHECK(ota_auth_psa_init(&real, &real_ctx, other));
    make_signed_image();
    f = run(&real, size, ota_crc32(img, size));
    CHECK_EQ_INT(f.reason, OTA_R_SIG_INVALID);
}

static void test_bad_key_fails_closed(void)
{
    static const uint8_t zero[OTA_PUBKEY_LEN] = { 0 };       /* the committed placeholder */
    CHECK(ota_auth_psa_init(&real, &real_ctx, zero));
    make_signed_image();
    uint32_t size = 200U + OTA_SIG_LEN;
    ota_fsm_t f = run(&real, size, ota_crc32(img, size));
    CHECK_EQ_INT(f.state, OTA_FAILED);
    CHECK_EQ_INT(f.reason, OTA_R_CRYPTO);                    /* never READY */
    CHECK_EQ_STR(ota_reason_name(f.reason), "crypto error");
}

int main(void)
{
    RUN(test_split_at_every_size);
    RUN(test_failure_reasons);
    RUN(test_genuine_signature);
    RUN(test_forgeries);
    RUN(test_bad_key_fails_closed);
    TEST_SUMMARY("test_ota_auth");
}
