# app/mbedtls

Project side of the vendored Mbed TLS (`third_party/mbedtls/`, never edited).

| File | What |
|---|---|
| `crypto_config.h` | which algorithms the library is built with (4.x configures crypto through `PSA_WANT_*` here): SHA-256, ECDSA P-256 verify, static allocator, external (refusing) random source |
| `generated/` | files the upstream CMake build generates from templates for this config: `psa_crypto_driver_wrappers.h`, `psa_crypto_driver_wrappers_no_static.c`, `tf_psa_crypto_config_check_*.h`. Committed so the firmware build needs neither Python nor CMake. |
| `mbedtls_config.h` | NOT used. A 3.6-style file from an earlier plan; 4.x ignores it. |

## Regenerating `generated/` (after changing `crypto_config.h` or updating Mbed TLS)
```
python3 -m venv /tmp/v && /tmp/v/bin/pip install jinja2 jsonschema
cmake -S third_party/mbedtls/tf-psa-crypto -B /tmp/mbed-build -DPython3_EXECUTABLE=/tmp/v/bin/python3 \
      -DTF_PSA_CRYPTO_CONFIG_FILE=$PWD/app/mbedtls/crypto_config.h -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF
cmake --build /tmp/mbed-build
cp /tmp/mbed-build/core/{psa_crypto_driver_wrappers.h,psa_crypto_driver_wrappers_no_static.c,tf_psa_crypto_config_check_*.h} app/mbedtls/generated/
```
The vendored tree has the CMake files removed; run the commands against a fresh upstream checkout
of the same tag (`git clone --branch v4.1.2 --recurse-submodules https://github.com/Mbed-TLS/mbedtls`)
and use its `tf-psa-crypto/` directory.
