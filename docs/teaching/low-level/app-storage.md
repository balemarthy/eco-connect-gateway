# Low-Level Code Decode: `app/storage/` (FatFs Log Persistence, RAM Tail & Cross-Task RPC)

**Files covered:** [storage_task.h](../../../app/storage/storage_task.h), [storage_task.c](../../../app/storage/storage_task.c).

---

## 1. Function Categories & Internal Flows

`storage_task.c` owns **three responsibilities** inside one single-threaded worker loop: (1) an 8-item RAM tail ring, (2) persistent JSON-lines logging to W25Q via FatFs, and (3) a serialized RPC executor (`storage_call()`) so other tasks (like OTA) can use FatFs without enabling FatFs reentrancy locks.

### Category A — Initialization & Task Loop
- `storage_start()`:
  - Creates static queue `q` (`8` $\times$ `sizeof(storage_msg_t)` where `kind` is `MSG_READING` or `MSG_CALL`).
  - Creates `call_lock` (`StaticSemaphore_t` mutex) and `call_done` (`StaticSemaphore_t` binary semaphore).
  - Registers `"history"` key in `registry`.
  - Registers `"storage"` with supervisor using **`30000 ms` window** (because `f_mkfs()` on a blank W25Q flash takes several seconds).
  - Spawns `storage` task (`768` words stack, priority `tskIDLE_PRIORITY + 1`).
- `storage_task()`:
  1. Calls `mount()` **after scheduler start** (W25Q SPI delays need FreeRTOS ticks).
  2. Loops on `xQueueReceive(q, &m, pdMS_TO_TICKS(1000U))` $\rightarrow$ `sup_checkin(sup_id)`.
  3. Dispatches `MSG_CALL` to `run_call()`, or `MSG_READING` to `tail_push()` + (if mounted) `append()`.

### Category B — RAM Tail & `"history"` Registry Getter
- `tail_push(r)`: Writes `tail[tail_count % 8] = *r; tail_count++;` inside `taskENTER_CRITICAL()`/`EXIT_CRITICAL()`. Works even when no W25Q chip or driver data path is present!
- `get_history(w, ctx)`: Snapshots `tail_count` and `tail[]` in one critical section, then formats `{"persisted":<bool>,"lines":<n>,"records":[...]}` oldest-first using `json_reading_put()`.

### Category C — W25Q / FatFs Mount, Append & Log Rotation
- `mount()`: Calls `w25q_init()` $\rightarrow$ `w25q_present()` $\rightarrow$ `f_mount(&fs, "", 1)`. If `FR_NO_FILESYSTEM`, formats using `static BYTE work[4096]` (`f_mkfs`), remounts, and opens `READINGS.LOG` (`FA_WRITE | FA_OPEN_APPEND`).
- `append(r)`: Serializes reading via `json_reading_write()` + `'\n'`, calls `f_write()`. Every `STORAGE_SYNC_EVERY = 16` lines, calls `f_sync()` (reduces flash wear) and `rotate_if_needed()` (if `f_size(&file) >= 256 KB`, closes, unlinks `READINGS.OLD`, renames `READINGS.LOG` $\rightarrow$ `READINGS.OLD`, reopens `READINGS.LOG`).

### Category D — Non-Blocking Producer & Synchronous Cross-Task RPC
- `storage_submit(r)`: Non-blocking (`0`-tick timeout) `xQueueSend` of `MSG_READING` called by `app_task`.
- `storage_call(fn, arg, result, timeout_ms)`: Allows another task (e.g., `ota_task`) to run `fn(arg)` **inside `storage_task`**:
  1. Takes `call_lock` mutex (serializes concurrent RPC callers).
  2. Stores `call_fn`, `call_arg`, sets `call_state = CALL_PENDING`, sends `MSG_CALL` on `q`.
  3. Waits on `call_done` up to `timeout_ms`.
  4. **Safe timeout/cancellation race guard:** If `xSemaphoreTake(call_done)` times out, enters critical section: if `call_state == CALL_PENDING`, marks `CALL_CANCELLED` and leaves (`run_call()` will see `!CALL_PENDING` and skip it). If already `CALL_RUNNING`, **must wait (`portMAX_DELAY`)** on `call_done` before returning so caller's context/buffers aren't freed mid-FatFs operation!

---

## 2. Interactions with Other Modules

```mermaid
flowchart LR
    APP["app_task.c (prio 3)"] -- "storage_submit(&r)<br/>non-blocking queue" --> Q["storage queue (depth 8)"]
    OTA["ota_storage_fatfs.c (prio 2)"] -- "storage_call(job)<br/>call_lock + MSG_CALL + call_done" --> Q
    Q --> STO["storage_task (prio 1)"]
    STO --> JSON["app/json/json_reading.c"]
    STO --> FF["third_party/fatfs (ff.c)<br/>FF_FS_REENTRANT = 0"]
    FF --> DISK["middleware/fatfs_port/diskio.c"] --> W25Q["drivers/w25q/w25q.c"] --> SPI["app/io/ (/SPI2/ CS 1)"]
    HTTP["http_router.c (GET /log)"] --> REG["registry (history)"] --> TAIL["get_history() -> RAM tail[]"]
```

---

## 3. FreeRTOS as the Backbone

- **Single-writer Actor pattern:** Because `storage_task` is the **only** task calling FatFs (`f_mount`, `f_open`, `f_write`, `f_read`, `f_sync`, `f_unlink`), FatFs builds cleanly with `FF_FS_REENTRANT = 0`—zero internal filesystem mutexes needed.
- **Priority inversion prevention on `/SPI2/`:** `storage_task` runs at `tskIDLE_PRIORITY + 1`, while `enc_rx` runs at `prio 5` and `tcpip` at `prio 4`. When `storage_task` locks `/SPI2/` (`IO_MODE_ZERO_COPY` mutex) for W25Q flash access, FreeRTOS priority inheritance temporarily boosts `storage_task` if `enc_rx` waits on `/SPI2/`.
- **Four FreeRTOS primitives in one module:**
  1. Static Queue (`q`, depth 8) — multiplexes data (`MSG_READING`) and RPC (`MSG_CALL`) so `storage_task` blocks in one place.
  2. Static Mutex (`call_lock`) — serializes callers of `storage_call()`.
  3. Static Binary Semaphore (`call_done`) — wakes caller when `run_call()` finishes.
  4. Critical sections (`taskENTER_CRITICAL`) — protects `tail[]` ring snapshot and `call_state` handshake (`CALL_PENDING` vs `CALL_CANCELLED`).

---

## Substack Code-Level Deep-Dive Angles
- **The Actor + RPC pattern (`storage_call`):** How to make a non-thread-safe C library (FatFs) safe across tasks using a single multiplexed queue + cancellation state machine (`CALL_PENDING` / `CALL_RUNNING` / `CALL_CANCELLED`).
- **Flash wear vs. data loss trade-off:** Syncing every 16 lines (`STORAGE_SYNC_EVERY`) and 256 KB `.LOG`/`.OLD` rotation, while keeping an 8-reading RAM tail working even with no flash media.
