# Low-Level Code Decode: `app/ota/` (HTTP Range OTA Downloader & Verifier)

**Files covered:** [ota_crc32.h](../../../app/ota/ota_crc32.h)/[.c](../../../app/ota/ota_crc32.c), [ota_reasm.h](../../../app/ota/ota_reasm.h)/[.c](../../../app/ota/ota_reasm.c), [ota_fsm.h](../../../app/ota/ota_fsm.h)/[.c](../../../app/ota/ota_fsm.c), [ota_storage.h](../../../app/ota/ota_storage.h), [ota_storage_ram.h](../../../app/ota/ota_storage_ram.h)/[.c](../../../app/ota/ota_storage_ram.c), [ota_storage_fatfs.h](../../../app/ota/ota_storage_fatfs.h)/[.c](../../../app/ota/ota_storage_fatfs.c), [ota_http_msg.h](../../../app/ota/ota_http_msg.h)/[.c](../../../app/ota/ota_http_msg.c), [ota_http.h](../../../app/ota/ota_http.h)/[.c](../../../app/ota/ota_http.c), [ota_task.c](../../../app/ota/ota_task.c).

*(Compiled only when `make DEMO=ota` is selected; pure-C core verified by `test_ota` [129 checks] and `test_ota_http` [77 checks].)*

---

## 1. Function Categories & Internal Flows

`app/ota/` cleanly separates **pure-C protocol/verification/reassembly logic**, **virtualized storage**, **lwIP transport**, and **FreeRTOS task orchestration**:

### Category A — Pure-C Core (Host-Tested)
1. **CRC-32 Verification ([ota_crc32.c](../../../app/ota/ota_crc32.c)):**
   - `ota_crc32_update()`, `ota_crc32_final()`, `ota_crc32()`.
   - IEEE 802.3 reflected polynomial `0xEDB88320` using a **16-entry nibble lookup table (64 B)** instead of a 1 KB byte table—optimizing flash footprint since verification runs once per download.
2. **Block Reassembler ([ota_reasm.c](../../../app/ota/ota_reasm.c)):**
   - `ota_reasm_init()`, `ota_reasm_add()`, `ota_reasm_have()`, `ota_reasm_next_missing()`, `ota_reasm_block_len()`, `ota_reasm_complete()`.
   - Tracks up to `OTA_REASM_MAX_BLOCKS` (`512` blocks = `64 B` bitmap for 256 KB @ 512 B blocks). Rejects out-of-range indices (`OTA_BLK_BAD_INDEX`), exact-length mismatches (`OTA_BLK_BAD_LENGTH`, only last block may be shorter), and ignores duplicates (`OTA_BLK_DUPLICATE`) without rewriting storage.
3. **Download State Machine ([ota_fsm.c](../../../app/ota/ota_fsm.c)):**
   - States: `OTA_IDLE` $\rightarrow$ `OTA_REQUESTED` $\rightarrow$ `OTA_DOWNLOADING` $\rightarrow$ `OTA_VERIFYING` $\rightarrow$ `OTA_READY` (or `OTA_FAILED`).
   - `ota_fsm_post(f, ev)` + wrappers (`ota_fsm_request`, `ota_fsm_begin`, `ota_fsm_block`, `ota_fsm_simple`, `ota_fsm_error`). Invalid events in a state return `OTA_FSM_IGNORED`.
   - `verify(f)` reads stored image back in `VERIFY_CHUNK = 64 B` slices, confirms 1 byte past `image_size` fails (exact size check), and compares `computed_crc == expected_crc`.
4. **HTTP/1.1 Range Message Codec ([ota_http_msg.c](../../../app/ota/ota_http_msg.c)):**
   - `ota_url_parse(url, out)`: Accepts strict `http://<IPv4>[:port]/<path>` (no DNS, no whitespace/control bytes).
   - `ota_http_range_request(...)`: Formats `GET <path> HTTP/1.1` with `Range: bytes=<first>-<last>` and `Connection: close`.
   - `ota_http_parse_head(...)`: Parses status code (`200`/`206`), `Content-Length`, and `Content-Range: bytes a-b/total`; rejects `Transfer-Encoding: chunked` and heads $\ge 512$ B.

### Category B — Storage Abstraction (`ota_storage_t` Vtable)
- **Interface ([ota_storage.h](../../../app/ota/ota_storage.h)):** `{ open, write, read, close, abort, capacity, ctx }`.
- **RAM Backend ([ota_storage_ram.c](../../../app/ota/ota_storage_ram.c)):** Fills buffer with `0xFF` on `open()` (emulating erased flash), used by host tests and `OTA_STORE=ram` (16 KB static buffer).
- **FatFs Backend ([ota_storage_fatfs.c](../../../app/ota/ota_storage_fatfs.c)):** Writes `OTA.BIN` (up to `256 KB`) on W25Q. Because FatFs has `FF_FS_REENTRANT = 0`, **every callback (`fat_open`, `fat_write`, `fat_read`, `fat_close`, `fat_abort`) packages parameters into `ota_fatfs_store_t` and runs `open_job`/`write_job`/etc. inside `storage_task` via `storage_call()`** (5 s timeout). `open_job()` pre-sizes the file via `f_lseek(size)` so out-of-order blocks can seek freely.

### Category C — HTTP Transport & Task Orchestrator
- **Transport ([ota_http.c](../../../app/ota/ota_http.c)):** `ota_http_get_range()` opens a fresh TCP `netconn` per block (`5000 ms` send/recv timeouts), exchanges request/response in `exchange()`, splits header vs. body inside static `head_buf[512]`, and copies payload into caller's `block_buf[512]`.
- **Task & Registry ([ota_task.c](../../../app/ota/ota_task.c)):**
  - `demo_start()` initializes selected store, `ota_fsm_init`, command queue `q` (`4` items), registers `"ota"` & `"ota_url"`, and creates `ota` task.
  - `ota_task()` waits on `q` (`1000 ms` timeout $\rightarrow$ `sup_checkin()`), runs `start()` $\rightarrow$ `download()` (fetches block 0 first to learn `range_total`, then loops on `ota_reasm_next_missing()` with up to `OTA_BLOCK_RETRIES = 3` per block and `abort_requested()` polling between blocks), triggers `OTA_EV_VERIFY`, and logs stack high-water mark via `uxTaskGetStackHighWaterMark(NULL)`.

---

## 2. Interactions with Other Modules

```mermaid
flowchart LR
    HTTP_R["http_router.c (POST /ota, GET /ota)"] --> REG["registry.c"]
    PROTO["proto_task.c (SET ota ..., GET ota)"] --> REG
    REG -- "set_ota() -> xQueueSend(q)\nget_ota() -> snapshot" --> OTA["ota_task (prio 2)"]
    OTA --> FSM["ota_fsm + ota_reasm + ota_crc32"]
    OTA --> OHTTP["ota_http.c (netconn Range GET)"] --> LWIP["lwIP tcpip (prio 4)"]
    FSM -- "OTA_STORE=ram" --> RAM["ota_storage_ram.c"]
    FSM -- "OTA_STORE=fatfs" --> FAT["ota_storage_fatfs.c"]
    FAT -- "storage_call(job)" --> STO["storage_task (prio 1) -> FatFs -> W25Q"]
```

---

## 3. FreeRTOS as the Backbone

- **Task & Stack:** `ota` task (`OTA_TASK_STACK_WORDS = 512` words = `2048 B`, priority `tskIDLE_PRIORITY + 2`, supervisor window `OTA_SUP_WINDOW_MS = 30000 ms`). Notice why stack is 512 words instead of 1024: **FatFs never runs on `ota`'s stack!**
- **Decoupled Command Queue:** `set_ota()` runs in `http` or `proto` task context and only pushes an 8-byte `ota_cmd_t` (`START`/`ABORT`/`RESET`) into static queue `q` (`0`-tick send). `ota_task` owns `fsm` exclusively.
- **Thread-Safe Status Snapshot:** `publish()` copies `ota_snap_t` under `taskENTER_CRITICAL()`/`EXIT_CRITICAL()` so `get_ota()` (`http`/`proto`) reads a consistent snapshot without locking `ota_task`. Same pattern protects `url_text[]`.
- **Cross-Task FatFs RPC (`storage_call`):** Offloads all `f_open`/`f_lseek`/`f_write`/`f_read`/`f_sync`/`f_unlink` calls to `storage_task`, keeping FatFs single-threaded (`FF_FS_REENTRANT = 0`).
- **Watchdog safety during retries:** `fetch()` calls `sup_checkin(sup_id)` before and after each `ota_http_get_range()` and sleeps `500 ms` (`vTaskDelay`) between retries.

---

## Substack Code-Level Deep-Dive Angles
- **Why HTTP Range per 512 B block?** Fits inside a single 1536 B `PBUF_POOL` frame, eliminates large RX buffers, and makes retries/out-of-order recovery trivial via a 64-byte bitmap.
- **Cross-task RPC pattern (`ota_storage_fatfs.c` $\rightarrow$ `storage_call()`):** How to keep FatFs non-reentrant (zero mutex overhead inside FatFs) while safely sharing the filesystem between logging and OTA.
- **64-byte nibble-table CRC32 + post-run `uxTaskGetStackHighWaterMark(NULL)`:** Concrete embedded flash/stack discipline in action.
