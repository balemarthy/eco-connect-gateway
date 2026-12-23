# 15 — Adding mbedTLS to Eco-Connect Gateway (Phase 1 Plan & Teaching Guide)

> **Status: superseded (2026-12-23). Do not implement from this note.** It plans a Mbed TLS 3.6-style SHA-256-only phase with `mbedtls_config.h`. The repo instead vendors **Mbed TLS 4.1.2** (TF-PSA-Crypto, configured by [app/mbedtls/crypto_config.h](../../app/mbedtls/crypto_config.h)) and ships **ECDSA P-256 signed OTA** (`make DEMO=ota OTA_VERIFY=signed`); see [docs/demos/ota.md](../demos/ota.md) and [app/mbedtls/README.md](../../app/mbedtls/README.md). Known errors kept below: the F411 has an RTC but no time source; "fits cleanly" for TLS was never measured. Kept for history only.


This guide lays out **Phase 1** of integrating **mbedTLS** into Eco-Connect Gateway (`STM32F411RE`, 512 KB flash / 128 KB RAM) for both **learning** and **teaching**.

The design follows the exact repository rules:
- Upstream mbedTLS code goes **unmodified** in `third_party/mbedtls/` (with its license file).
- Project configuration lives outside `third_party/` in [app/mbedtls/mbedtls_config.h](../../app/mbedtls/mbedtls_config.h).
- Default `DEMO=none` stays untouched until you explicitly opt in.

---

## 1. Current Memory Headroom & Why Phasing Matters

From [docs/demos/README.md](../demos/README.md) and [docs/memory-budget.md](../memory-budget.md):

| Build | Flash (of 512 KB) | RAM (of 128 KB) | Free RAM |
|---|---|---|---|
| `DEMO=none` | 98,572 B | 90,216 B | ~38 KB |
| `DEMO=mqtt` (plain TCP) | 114,924 B | 95,128 B | ~33 KB |

- **Flash is plentiful** (~400 KB free).
- **RAM is the real teaching constraint** (~33–38 KB free before TLS buffers). Starting with **SHA-256 only** gives trainees a clean, tiny, zero-heap entry point before introducing entropy, static pools, and TLS 1.2 buffers.

---

## 2. Phase 1 Config File: `app/mbedtls/mbedtls_config.h`

Already created at [app/mbedtls/mbedtls_config.h](../../app/mbedtls/mbedtls_config.h). It enables only:
- `MBEDTLS_PLATFORM_C`, `MBEDTLS_PLATFORM_MEMORY`, `MBEDTLS_NO_PLATFORM_ENTROPY`
- `MBEDTLS_SHA256_SMALLER` (trades a little CPU speed for smaller flash)
- `MBEDTLS_MD_C`, `MBEDTLS_SHA256_C`

Notice what is **intentionally disabled** in Phase 1:
- No `MBEDTLS_FS_IO` (no POSIX files on bare FreeRTOS)
- No `MBEDTLS_NET_C` (mbedTLS will later use lwIP `netconn` via custom BIO callbacks)
- No `MBEDTLS_HAVE_TIME` / `MBEDTLS_HAVE_TIME_DATE` (STM32F411RE has no RTC/wall clock yet)
- No `ENTROPY` / `CTR_DRBG` yet (STM32F411RE has no hardware TRNG peripheral)

---

## 3. Vendoring the Minimal Subset into `third_party/mbedtls/`

Once you download an upstream **Mbed TLS 3.6 LTS** release (Apache-2.0 or GPL-2.0-or-later), copy only what is needed—keeping `LICENSE` intact:

```text
third_party/mbedtls/
  LICENSE
  include/mbedtls/         # public headers (sha256.h, md.h, platform.h, ...)
  library/
    sha256.c
    md.c
    platform.c
    platform_util.c
    constant_time.c
```

Then add one row to [third_party/README.md](../../third_party/README.md) recording the exact version, license, and where the config lives (`app/mbedtls/mbedtls_config.h`).

*(When compiling, pass `-DMBEDTLS_CONFIG_FILE='"mbedtls_config.h"' -Iapp/mbedtls -Ithird_party/mbedtls/include`.)*

---

## 4. How Phase 1 Plugs Into OTA (`OTA_VERIFY_SHA256`)

[app/config/app_config.h](../../app/config/app_config.h) already has the placeholder:

```c
#define OTA_VERIFY_CRC32        1
#define OTA_VERIFY_SHA256       0
#ifndef OTA_VERIFY
#define OTA_VERIFY              OTA_VERIFY_CRC32
#endif
```

To mirror [app/ota/ota_crc32.h](../../app/ota/ota_crc32.h) / [.c](../../app/ota/ota_crc32.c):
1. Add a thin wrapper `app/ota/ota_sha256.h/.c`:
   - `ota_sha256_init(ctx)` → `mbedtls_sha256_init()` + `mbedtls_sha256_starts(ctx, 0)` (`0` = SHA-256, not SHA-224)
   - `ota_sha256_update(ctx, data, len)` → `mbedtls_sha256_update()`
   - `ota_sha256_final(ctx, out[32])` → `mbedtls_sha256_finish()` + `mbedtls_sha256_free()`
2. Note the **tiny RAM cost**: one `mbedtls_sha256_context` is ~108 bytes on the stack—no heap needed!
3. Wire into `verify()` in [app/ota/ota_fsm.c](../../app/ota/ota_fsm.c) under `#if OTA_VERIFY == OTA_VERIFY_SHA256` (just like `ota_crc32_update()` loops over 64-byte `VERIFY_CHUNK` slices).
4. Add host tests in `tests/` comparing `ota_sha256()` output against known vectors (empty string `""`, `"abc"`, `"123456789"`, and a multi-chunk stream matching Python `hashlib.sha256`).

---

## 5. Step-by-Step Teaching Roadmap

| Stage | What You Enable | What Trainees Learn |
|---|---|---|
| **1A — SHA-256** | `MBEDTLS_SHA256_C`, `MBEDTLS_SHA256_SMALLER` | Why mbedTLS is configured via header macros (`mbedtls_config.h`); streaming `init/update/finish`; CRC-32 (error detection) vs. SHA-256 (cryptographic digest). |
| **1B — Static Allocator** | `MBEDTLS_MEMORY_BUFFER_ALLOC_C` | How to keep crypto libraries out of `heap_4` using a fixed static byte array and measure peak usage. |
| **2A — TLS 1.2 PSK** | `AES`, `GCM`, `CTR_DRBG`, `ENTROPY_HARDWARE_ALT`, `SSL_CLI_C`, `KEY_EXCHANGE_PSK_ENABLED` | Writing `mbedtls_hardware_poll()` (and why STM32F411RE lacks a real TRNG); wiring `mbedtls_ssl_set_bio()` over [mqtt_transport_lwip.c](../../app/mqtt/mqtt_transport_lwip.c). |
| **2B — TLS 1.2 ECDHE-ECDSA** | `BIGNUM`, `ECP` (`SECP256R1`), `ECDH`, `ECDSA`, `X509_CRT_PARSE_C` | Public-key certificates, CA trust anchor, why missing RTC affects certificate expiry, and measuring exact flash/RAM growth in the `.map` file. |
