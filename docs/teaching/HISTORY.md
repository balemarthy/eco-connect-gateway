# Session History (read this first)

A short log of each working session, oldest first (new entries go at the end). A new session reads this file and the note it points to instead of re-reading the code. One entry per session: date, branch, commits, what changed, what is open.

---

## 2026-12-26

- **Branches:** `feat/mbedtls-signed-ota` (main work, not merged to `main`); `fix/http-deadline-netconn-write` (from `d27efd4`, pushed, not merged).
- **Commits:**
  - `d27efd4`: notes 17-23 (session guide, BSP, HTTP/JSON/registry, serial protocol, slow-client bug, F767 port, SQLite), `tools/proto_frame.py`, `tools/http_trickle.py`.
  - `fc140d0` (fix branch): HTTP 5 s request deadline, check-in after the read, 1 s send timeout, `send_response()`; echo `echo_back()` and OTA request use `netconn_write_partly` with a byte-count check.
  - `3b4f25e` (fix branch): note 24 (the fix in plain words, reading order); note 21 status and section 9.5 correction.
- **Facts established (do not re-derive):**
  - lwIP 2.2.0: with a send timeout set, `netconn_write()` returns `ERR_VAL` and sends nothing (`api_lib.c` 1008-1018).
  - A write with a send timeout **waits**, at most the timeout + up to 1 s (TCP poll), not "never blocks" (`api_msg.c` 1664-1676).
  - A receive timeout of 0 = wait forever (`sys_arch.c` 396-398).
  - Build: Arm GNU Toolchain 13.3.Rel1 (scratch download, not installed). Six variants build; 6 warnings, all in vendored ST HAL. Host tests: 10 suites, 1053 checks.
- **Open:** run the board tests in note 21 section 12; merge decisions; LICENSE copyright name; CI parked.
- **Reading order:** note 24, Part 1.

## 2026-12-27

- **Branch:** `docs/bsp-made-simple` (started by Vamsi; `docs/teaching/handouts/` untracked, his work).
- Decision: keep this history log, so new sessions start from here instead of re-reading code.
- Question: one SQLite application, with only the third-party code it needs, to save space?
- Measured (scratch, not committed): SQLite 3.55.0 for Cortex-M4 `-Os`: 424 KB code full, 348 KB with amalgamation-safe `SQLITE_OMIT_*` (grammar omits need canonical sources). Added to note 23.
- Measured: `DEMO=none` flash ~100 KB by component: lwIP 36.7 KB code (+ ~8.7 KB strings before merge), app 20 KB, FreeRTOS 9.5 KB, FatFs 6.6 KB, ST HAL 5.7 KB, bsp/drivers 4.5 KB, libc 3.8 KB; RAM: lwIP 30.7 KB, app 37.5 KB (stacks, buffers), FreeRTOS 18.8 KB (16 KB heap_4).
- Map caveat: `.rodata.str*` are listed before merging (25.3 KB listed, 12.6 KB stored).
- Proposed: build profiles (`NET=0/1`, `FATFS=0/1`, `SQLITE=0/1`); an SQLite profile without lwIP.
- Done: `make NET=0`, commit `25e3d97` on `feat/net-profile` (from `3b4f25e`, pushed, not merged). Leaves out lwIP, `app/net`, `app/http`, `middleware/lwip_port`, the ENC28J60 driver and the EXTI4 handler; their headers leave the include path too, so a stray include fails the build. Files: `Makefile`, `app/main.c`, `app/core/supervisor.c`, `app/registry/commands.c` (+ `.h` comment), `bsp/stm32f4xx_it.c`. Default `APP_NET 1` when the define is missing. `DEMO=tcp_echo|mqtt|ota` with `NET=0` stops with an error.
  - Measured (linker): `DEMO=none` flash 99672 -> 44728 B (-54.9 KB), RAM 90216 -> 52400 B (-37.8 KB). `DEMO=plusio NET=0`: text 46092, bss 56476.
  - NET=1 builds: text identical to before for all 7 variants. 0 lwIP/ENC/HTTP symbols in the NET=0 ELF (138 in NET=1). Host tests pass.
  - Found by the include-path trick: `bsp/stm32f4xx_it.c` included `enc28j60.h` (EXTI4 handler).
  - With NET=0 the registry `status` has no `link`/`ip`, `version` has no `lwip`. ENC28J60 stays idle: CS high from `io_spi` open, reset released in `board_init`.
  - Not done: board run; the 16 KB FreeRTOS heap is unchanged (could shrink once `heap_min` is read on the board).
  - SQLite on the F411, on paper: 44.7 KB + ~350 KB = ~395 KB of 512 KB flash.

## 2026-12-28

- **Branch:** `feat/net-profile`, commit `dce4579` (pushed, not merged): `make FATFS=0`.
  - Leaves out FatFs, `middleware/fatfs_port/diskio.c` and the W25Q driver; their include paths too. Storage task keeps the RAM tail; registry `history` reports `"persisted":false`.
  - `DEMO=ota FATFS=0` needs `OTA_STORE=ram` (error otherwise); `ota_task.c` includes the FatFs store only for the FatFs store.
  - Build dirs: `build/nofs/`, `build/nonet-nofs/`, `build/demo-x-nofs/`.
- **Measured (linker, `DEMO=none`, flash / RAM bytes):** normal 99672 / 90216; `FATFS=0` 91760 / 81896; `NET=0` 44728 / 52400; `NET=0 FATFS=0` 36744 / 44080.
  - `NET=0 FATFS=0` by component (map, strings excluded): app 15.4 KB, FreeRTOS 8.3 KB, ST HAL 5.7 KB, libc 3.6 KB, bsp 1.4 KB.
- **Checks:** 15 build variants pass; host tests pass (10 suites). FATFS=1 sizes unchanged; `.bin` vs `25e3d97` differs only in 3 `configASSERT` `__LINE__` values.
- **Lesson (do not re-derive):** link order and the order of `static` variables change `.data`/`.bss` padding (+4/+8 bytes seen) with `-fdata-sections`; keep both to compare images.
- **Open:** board run of NET=0 and FATFS=0; storage stack (768 words) and 16 KB heap sized for the full build, shrink after reading `heap_min` and stack high-water on the board; `SQLITE=1` profile not started.
- **`make SQLITE=1`**, commit `cadbcca` on `feat/net-profile` (pushed, not merged).
  - SQLite 3.55.0 amalgamation vendored in `third_party/sqlite/` (zip SHA3-256 `d1ae05ff...4214` matches sqlite.org). Options `app/db/sqlite_cfg.h` (forced with `-include`); VFS that opens no files `app/db/sqlite_os.c`; `app/db/reading_db.c`: `:memory:` table, last 256 readings, 3 prepared statements.
  - Storage task is the only SQLite user; registry `db` via `storage_call()` (rows, min/max/avg, heap, stack free); `version` adds `sqlite`.
  - Measured (linker, flash / RAM B): `NET=0 FATFS=0 SQLITE=1` 395128 / 101552; `NET=0 SQLITE=1` 403112 / 109872; with network: RAM overflow 16616 B (FATFS=0: 8296 B).
  - Cortex-M4 (QEMU `mps2-an386`, `tools/qemu_m4/run.sh`): smallest heap 37 KB, stack 4280 B -> heap 48 KB, storage stack 768 -> 1536 words. Host test `tests/test_db.c`: needs 42 KB (64-bit).
- **Facts established (do not re-derive):**
  - memsys5 rounds to powers of two: 1 KB page + header = 2 KB block; 512-byte pages cost 11 KB less heap (host).
  - `SQLITE_OMIT_DATETIME_FUNCS` keeps `current_*` on newlib `gmtime`/`strftime` -> `malloc`, tz code, `abort`. Leaving the option out: 2.9 KB smaller, SQLite needs only `mem*`/`str*`.
  - `configASSERT` `__LINE__` > 255 needs `mov.w` (4 B) instead of `movs` (2 B): +16 B with no logic change.
  - `pthread_attr_setstack` needs page-aligned stacks on macOS; host stack test dropped (also not portable to MSYS2).
- **Note 23:** dated correction added: SQLite fits the F411 without networking; not with it.
- **Open:** board run (`db` heap_peak, stack_free_words); file VFS (LittleFS first, wear); `SQLITE_MAX_EXPR_DEPTH=0` only safe for fixed SQL.
