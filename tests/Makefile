# Host unit tests for the pure-C modules (no RTOS, no HAL).
#
#   make -C tests          build and run every test
#   make -C tests clean
#
# Needs a host C compiler as HOSTCC (default gcc), e.g. MSYS2 ucrt64 gcc on Windows.

HOSTCC ?= gcc
BUILD  := build
.DEFAULT_GOAL := all

ifeq ($(OS),Windows_NT)
EXE := .exe
else
EXE :=
endif

CFLAGS := -std=c11 -O1 -g -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -Werror \
          -I. -I../app/json -I../app/core -I../app/proto -I../app/registry -I../app/http \
          -I../app/ota -I../app/config

# test name -> sources under test (DEFS_<test>: extra -D for that test only)
SRC_test_json := ../app/json/json_writer.c ../app/json/json_parser.c ../app/json/json_reading.c
SRC_test_serial_protocol := ../app/proto/serial_protocol.c
SRC_test_registry := ../app/registry/registry.c ../app/json/json_writer.c
SRC_test_http := ../app/http/http_router.c ../app/http/http_response.c ../app/registry/registry.c \
                 ../app/json/json_writer.c ../app/json/json_parser.c

SRC_test_fsm := ../app/core/gateway_fsm.c
# supervisor window check is header-only (app/core/sup_window.h)
SRC_test_supervisor :=

# OTA demo core (pure C): CRC32, block reassembly, RAM store, download state machine
SRC_test_ota := ../app/ota/ota_crc32.c ../app/ota/ota_reasm.c ../app/ota/ota_storage_ram.c \
                ../app/ota/ota_fsm.c
# OTA HTTP pieces + the /ota route, with the router built as in make DEMO=ota
SRC_test_ota_http := ../app/ota/ota_http_msg.c ../app/http/http_router.c ../app/http/http_response.c \
                     ../app/registry/registry.c ../app/json/json_writer.c ../app/json/json_parser.c
DEFS_test_ota_http := -DAPP_DEMO=1 -DAPP_DEMO_OTA=1

# IO layer core + transfer modes on a test board table, FreeRTOS stand-ins in stubs/
SRC_test_io := ../app/io/io_core.c ../app/io/io_mode_polled.c ../app/io/io_mode_circ_buf.c \
               ../app/io/io_mode_char_queue.c ../app/io/io_mode_zero_copy.c stubs/freertos_stub.c
DEFS_test_io := -Istubs -I../app/io

# Signed OTA: state machine + real Mbed TLS backend. The vendored crypto library is built once
# into $(BUILD)/mbedtls/*.o with the library's own (looser) warning level; only our code is -Werror.
MBED      := ../third_party/mbedtls/tf-psa-crypto
MBED_GEN  := ../app/mbedtls/generated
MBED_CFG  := -DTF_PSA_CRYPTO_CONFIG_FILE='"crypto_config.h"' -I../app/mbedtls
MBED_INC  := -I$(MBED_GEN) -I$(MBED)/include -I$(MBED)/core -I$(MBED)/drivers/builtin/include \
             -I$(MBED)/drivers/builtin/src -I$(MBED)/dispatch -I$(MBED)/platform \
             -I$(MBED)/utilities -I$(MBED)/extras
MBED_SRCS := $(wildcard $(MBED)/core/*.c) $(wildcard $(MBED)/drivers/builtin/src/*.c) \
             $(wildcard $(MBED)/platform/*.c) $(wildcard $(MBED)/utilities/*.c) \
             $(MBED_GEN)/psa_crypto_driver_wrappers_no_static.c
MBED_OBJS := $(patsubst %.c,$(BUILD)/mbedtls/%.o,$(notdir $(MBED_SRCS)))
vpath %.c $(sort $(dir $(MBED_SRCS)))

$(BUILD)/mbedtls/%.o: %.c
	@mkdir -p $(BUILD)/mbedtls
	$(HOSTCC) -std=gnu11 -O1 -w $(MBED_CFG) $(MBED_INC) -c $< -o $@

SRC_test_ota_auth := ../app/ota/ota_fsm.c ../app/ota/ota_reasm.c ../app/ota/ota_crc32.c \
                     ../app/ota/ota_storage_ram.c ../app/ota/ota_auth_psa.c
DEFS_test_ota_auth := $(MBED_CFG) -isystem$(MBED_GEN) -isystem$(MBED)/include -isystem$(MBED)/dispatch \
                     -isystem$(MBED)/drivers/builtin/include
OBJS_test_ota_auth := $(MBED_OBJS)
$(BUILD)/test_ota_auth$(EXE): $(MBED_OBJS)

# Readings database on the real SQLite amalgamation, with the firmware's options (make SQLITE=1).
# sqlite3.c is built once, with its own warning level, like Mbed TLS above.
SQLITE     := ../third_party/sqlite
SQLITE_OBJ := $(BUILD)/sqlite/sqlite3.o
$(SQLITE_OBJ): $(SQLITE)/sqlite3.c ../app/db/sqlite_cfg.h
	@mkdir -p $(BUILD)/sqlite
	$(HOSTCC) -std=gnu11 -O1 -w -include ../app/db/sqlite_cfg.h -c $< -o $@

SRC_test_db  := ../app/db/reading_db.c ../app/db/sqlite_os.c
DEFS_test_db := -I../app/db -isystem$(SQLITE)
OBJS_test_db := $(SQLITE_OBJ)
$(BUILD)/test_db$(EXE): $(SQLITE_OBJ) ../app/db/reading_db.h ../app/db/reading_db.c ../app/db/sqlite_os.c

TESTS := test_json test_serial_protocol test_registry test_http test_fsm test_supervisor test_ota test_ota_http \
         test_io test_ota_auth test_db

BINS := $(addprefix $(BUILD)/,$(addsuffix $(EXE),$(TESTS)))

.PHONY: all test clean
all: test

test: $(BINS)
	@for t in $(BINS); do echo "== $$t"; ./$$t || exit 1; done
	@echo "ALL HOST TESTS PASS"

$(BUILD)/%$(EXE): %.c test_util.h Makefile
	@mkdir -p $(BUILD)
	$(HOSTCC) $(CFLAGS) $(DEFS_$*) $< $(SRC_$*) $(OBJS_$*) -o $@

clean:
	rm -rf $(BUILD)
