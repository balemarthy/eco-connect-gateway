# third_party

Vendored code. Files here are copied unmodified from their upstream release and keep their
licence files and headers. Project changes never go in this folder: configuration lives in
`app/` (FreeRTOSConfig.h), `bsp/` (stm32f4xx_hal_conf.h) and `middleware/` (lwipopts.h, ffconf.h).

| Folder | Component | Version | Licence | Added in |
|---|---|---|---|---|
| `cmsis/` | Arm CMSIS-Core(M) headers + ST CMSIS device headers for STM32F4xx | CMSIS-Core 5.1 (core_cm4 V5.0.8), device 2.6.8 | Apache-2.0 | step 01 |
| `stm32f4xx_hal/` | STM32F4 HAL drivers (subset) | 1.8.1 | BSD-3-Clause | step 02 |
| `freertos/` | FreeRTOS-Kernel (core, GCC/ARM_CM4F port, heap_4) | V11.1.0 | MIT | step 03 |
| `lwip/` | lwIP TCP/IP stack (`src/` + FreeRTOS `sys_arch` from contrib) | 2.2.0 | BSD-3-Clause | step 08 |
| `fatfs/` | FatFs generic FAT file system module | R0.16 | FatFs licence (BSD-style, 1 clause) | step 16 |
| `coreMQTT/` | coreMQTT MQTT 3.1.1 client (`source/` + LICENSE, README, CHANGELOG, manifest) | v2.3.1+ (main-branch snapshot after v2.3.1) | MIT | ext-demos; linked only by `make DEMO=mqtt` |
| `mbedtls/` | Mbed TLS 4.1.2 LTS, the crypto part only: `tf-psa-crypto/` core, drivers/builtin, drivers/p256-m, drivers/everest, include, platform, dispatch, utilities, extras (no TLS yet, no tests, no CMake files) | 4.1.2 (TF-PSA-Crypto `6315e15`) | Apache-2.0 OR GPL-2.0-or-later (we use it under Apache-2.0) | signed OTA; linked only by `make DEMO=ota OTA_VERIFY=signed` |

Only the parts that the build needs are copied. FatFs: the template `ffconf.h` and
`diskio.c` are not copied; ours are in `middleware/fatfs_port/` (an `ffconf.h` next to `ff.h`
would be picked first by `#include "ffconf.h"`). The table is the single place to look up
versions when you update a component. coreMQTT: its configuration header `core_mqtt_config.h`
is in `app/mqtt/`; `source/include/stdbool.readme` / `stdint.readme` and the tests are not copied.

Mbed TLS: configuration is `app/mbedtls/crypto_config.h`; the files its build generates from templates
(driver wrappers, config checks) are kept in `app/mbedtls/generated/` (how: `app/mbedtls/README.md`). 3.6 LTS was
not chosen because its support ends in March 2027 (4.1 LTS: March 2029). Licence texts: `mbedtls/LICENSE`.
