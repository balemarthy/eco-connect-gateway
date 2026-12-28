#!/bin/bash
# Measure the SQLite readings database (app/db/) on an emulated Cortex-M4.
#
#   tools/qemu_m4/run.sh          (from the repo root)
#
# Builds app/db/reading_db.c, app/db/sqlite_os.c and third_party/sqlite/sqlite3.c with the
# firmware's CPU flags and SQLite options (app/db/sqlite_cfg.h), links them with m4_main.c
# for QEMU's mps2-an386 board (Cortex-M4 + FPU), and runs it with semihosting output.
# It prints the smallest SQLite heap that runs the workload of tests/test_db.c and the stack
# that workload uses. This is not the firmware: no FreeRTOS, no HAL, the STM32 is not
# emulated. Needs arm-none-eabi-gcc (with newlib rdimon) and qemu-system-arm on PATH.
#
# Result on 2026-12-28 (Arm GNU 13.3.Rel1, QEMU 11.1.0, SQLite 3.55.0):
#   smallest heap: 37 KB, peak at that size 35840 B
#   stack used by the workload: 4280 B
set -e
cd "$(dirname "$0")/../.."
OUT=tools/qemu_m4/build
MCU="-mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard"
CF="$MCU -Os -g -ffunction-sections -fdata-sections -std=gnu11"
INC="-Iapp/db -Iapp/core -Ithird_party/sqlite"
mkdir -p $OUT
arm-none-eabi-gcc $CF -w -include app/db/sqlite_cfg.h -c third_party/sqlite/sqlite3.c -o $OUT/sqlite3.o
arm-none-eabi-gcc $CF -Wall -Wextra $INC -c app/db/reading_db.c -o $OUT/reading_db.o
arm-none-eabi-gcc $CF -Wall -Wextra $INC -c app/db/sqlite_os.c -o $OUT/sqlite_os.o
arm-none-eabi-gcc $CF -Wall $INC -c tools/qemu_m4/m4_main.c -o $OUT/m4_main.o
arm-none-eabi-gcc $MCU --specs=rdimon.specs -T tools/qemu_m4/qemu.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments \
  $OUT/m4_main.o $OUT/reading_db.o $OUT/sqlite_os.o $OUT/sqlite3.o -lrdimon -lc -lm -o $OUT/m4.elf
qemu-system-arm -machine mps2-an386 -nographic -monitor none -serial none \
  -semihosting-config enable=on,target=native -kernel $OUT/m4.elf
