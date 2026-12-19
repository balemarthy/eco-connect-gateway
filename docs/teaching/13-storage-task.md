# 13 — Walkthrough: The Storage Task (`app/storage/storage_task.c`)

## Session Goal
Follow a reading from the moment the app task hands it over until it is a line in a file on a SPI NOR flash chip. Along the way, explain the two pieces of background that make the code make sense: **how NOR flash behaves** and **how FatFs works on top of it**. Then explain `f_sync`, rotation, and `storage_call` / `run_call` in simple terms.

Files: [storage_task.c](../../app/storage/storage_task.c), [storage_task.h](../../app/storage/storage_task.h), [diskio.c](../../middleware/fatfs_port/diskio.c), [ffconf.h](../../middleware/fatfs_port/ffconf.h), [w25q.c](../../drivers/w25q/w25q.c), [w25q.h](../../drivers/w25q/w25q.h), [ff.c](../../third_party/fatfs/source/ff.c).

---

## 0. Read This First: the Flash Data Path Is Not Written Yet

In this repository the W25Q driver has its probe code (`w25q_init`, status, busy-wait), but the three data calls are a **mentee task** and return `W25Q_ERR_NOT_READY`:

- `w25q_read()` ([w25q.c:134](../../drivers/w25q/w25q.c#L134))
- `w25q_page_program()` ([w25q.c:144](../../drivers/w25q/w25q.c#L144))
- `w25q_sector_erase()` ([w25q.c:153](../../drivers/w25q/w25q.c#L153))

What happens today:

1. `disk_initialize()` ([diskio.c:23](../../middleware/fatfs_port/diskio.c#L23)) tries one `w25q_read` as a probe, which fails, so the drive stays `STA_NOINIT`.
2. `f_mount()` therefore fails, and `mount()` returns `false`.
3. The task logs `no media, logging off` and keeps serving the RAM tail.

So the file part of the storage task does **not run yet** in the current build. Everything below about writing to flash describes the **designed behaviour**: how it works once the three driver functions are implemented. The queue, the RAM tail, `GET /log` and `storage_call` already work.

---

## 1. Background A: How NOR Flash Behaves (the critical missing piece)

A W25Q chip is **SPI NOR flash**. It does not behave like RAM or like a hard disk. Four facts drive the whole design:

| # | Fact | Consequence |
|---|---|---|
| 1 | **Reading** is easy: any address, any length (`03h` + 24-bit address, then clock out bytes). | `w25q_read` is simple. |
| 2 | **Programming** can only turn bits from **1 to 0**, never 0 to 1. A blank chip reads `FFh` (all ones). | You can write a byte once. You cannot change it back by programming. |
| 3 | **Erasing** is the only way to get 1s back, and it works on a whole **4 KB sector** at a time (`20h`). Erased bytes read `FFh`. | You can't rewrite 1 byte in place. To change anything inside a sector you erase the whole sector, then program all of it again. |
| 4 | **Programming** is done in **pages of at most 256 bytes**, and one program command must not cross a 256-byte page boundary (the address wraps inside the page). | A 4 KB sector is programmed as **16 page-program commands** (16 x 256 = 4096). |

Two more practical facts, from the contract in [w25q.h](../../drivers/w25q/w25q.h):

- **Every program/erase needs `WRITE ENABLE` (`06h`) first**, then the command, then you **poll the status register** (`05h`, `BUSY` bit) until the chip finishes. Typical limits in the header: page program 3 ms max, 4 KB sector erase 400 ms max (the code allows 5 ms and 500 ms).
- **Each sector survives only a limited number of erases** (commonly about 100,000; check your chip's datasheet). Flash wears out by **erase cycles**, not by reads.

### What this means: "write amplification"

Appending one 55-byte line to a file does not cost 55 bytes of flash work. If that line lives in a sector that already holds data, the chip must:

```text
erase the whole 4 KB sector        (slow: up to ~400 ms)
program 16 pages x 256 B           (up to ~3 ms each)
```

That is why this design works hard to **write to the chip as rarely as possible**.

---

## 2. Background B: How FatFs Sits on Top

FatFs is a generic FAT file system library. It knows nothing about SPI or flash. It talks to storage through a small set of functions that **you** provide, in [diskio.c](../../middleware/fatfs_port/diskio.c):

```text
 storage_task.c      f_open / f_write / f_sync / f_close ...      (the file API)
        │
 ff.c   │  FAT logic: directory entries, cluster chains, one RAM "window"
        │
 diskio.c  disk_read / disk_write / disk_ioctl / disk_initialize  (the glue)
        │
 w25q.c    w25q_read / w25q_sector_erase / w25q_page_program      (flash driver)
        │
 SPI2 via the IO layer (/SPI2/, chip select PB1)
```

### One FatFs "sector" = one flash erase sector

[ffconf.h](../../middleware/fatfs_port/ffconf.h) sets `FF_MIN_SS = FF_MAX_SS = 4096`, so FatFs's logical sector is exactly the chip's 4 KB erase sector. `disk_write` ([diskio.c:53](../../middleware/fatfs_port/diskio.c#L53)) then does, for each sector:

```c
w25q_sector_erase(base);                              // erase 4 KB
for (off = 0; off < 4096; off += 256)
    w25q_page_program(base + off, &buff[off], 256);   // 16 pages
```

Because the FatFs sector and the erase sector are the same size, writing a FatFs sector never disturbs a neighbour.

### What a file append touches

A FAT volume has a few kinds of sectors. Growing a file can touch more than one:

| Where | What it holds | Changed when |
|---|---|---|
| **Data sector** | the actual bytes of your lines | every append |
| **Directory entry** (a sector in the directory area) | file name, **size**, start cluster, time | the file's size changes (written at `f_sync`/`f_close`) |
| **FAT table** | the chain "cluster 7 is followed by cluster 8" | the file grows into a new cluster |

### The shared RAM window (`FF_FS_TINY 1`)

With `FF_FS_TINY 1` ([ffconf.h](../../middleware/fatfs_port/ffconf.h)), FatFs keeps **one 4 KB buffer** (`fs->win`, "the window") shared by everything, instead of one per open file. `f_write` ([ff.c:4097](../../third_party/fatfs/source/ff.c#L4097)) does this for each call:

```c
move_window(fs, fp->sect);                        // make the file's sector the window
memcpy(fs->win + fp->fptr % SS(fs), wbuff, wcnt); // copy your bytes into RAM
fs->wflag = 1;                                    // mark the window "dirty"
```

So **`f_write` only copies into RAM and sets a dirty flag. It does not touch the flash.** The dirty window is written to the chip (`sync_window` then `disk_write`) only when:

- the window has to move to a **different sector** (for example, your lines filled the 4 KB sector), or
- `f_sync` / `f_close` is called.

---

## 3. Why JSON?

Each reading becomes **one JSON object on one line**, for example:

```text
{"node":1,"value":25.10,"timestamp":12345,"seq":12}
```

Reasons it was chosen ([json_reading.h](../../app/json/json_reading.h)):

| Reason | Detail |
|---|---|
| **Reuse** | `json_reading_write` is the same function that builds HTTP and serial replies, with no second format to maintain. |
| **Self-contained lines** | Append-only. One line = one complete record. If power is cut mid-line, only the **last** line is damaged and a reader can skip it. |
| **Readable anywhere** | The FAT volume can be read on a PC. A person or a script can open `READINGS.LOG` and understand it with no decoder. |
| **No framing logic** | `'\n'` is the record separator. |

The cost is size: about 55 to 100 bytes per reading (`JSON_READING_MAX` is 112) where a binary record could be about 16. With the default sensor interval of 2 s (`SENSOR_INTERVAL_DEFAULT_MS` in [sensor.h](../../app/sensor/sensor.h)), that is easy to afford.

---

## 4. The Path of One Reading

```text
app_task                         queue (8 slots)                 storage_task
────────                         ───────────────                 ────────────
storage_submit(&r)  ──copy──▶   [ MSG_READING | r ]  ──────▶   xQueueReceive (blocks, 1 s timeout)
 returns at once                                                  1. sup_checkin
                                                                  2. tail_push(r)      always (RAM)
                                                                  3. append(r)         only if mounted
```

### 4.1 `storage_submit` ([storage_task.c:230](../../app/storage/storage_task.c#L230))

- Copies the reading into a queue message, so the app task can reuse its variable.
- Uses timeout `0`, so it never blocks. If the 8-slot queue is full it returns `false`, the app task logs "storage queue full", and **that reading is dropped** (it is not retried).
- This is why storage is a separate task: slow flash (hundreds of ms per sector) never stalls the app task.

### 4.2 Startup: `mount()` ([storage_task.c:125](../../app/storage/storage_task.c#L125))

1. `w25q_init()`: probe the chip, after the scheduler started (the driver needs delays).
2. No chip: return false (no media).
3. `f_mount(&fs, "", 1)`: `""` is the default drive and `1` means **mount now**, so FatFs reads the chip immediately.
4. Blank chip (`FR_NO_FILESYSTEM`): `f_mkfs` formats it, then it mounts again. `FM_SFD` means no partition table. The `work[]` buffer is `static` so it isn't on the small task stack.
5. `open_log()` opens `READINGS.LOG` with `FA_OPEN_APPEND` and leaves it **open** for the life of the task.

The supervisor window for this task is **30 s** ([storage_task.c:224](../../app/storage/storage_task.c#L224)) because a first format of a blank chip takes a long time (every sector erase is up to 400 ms).

### 4.3 The loop ([storage_task.c:199](../../app/storage/storage_task.c#L199))

```c
for (;;) {
    got = xQueueReceive(q, &m, pdMS_TO_TICKS(1000U));   // blocks up to 1 s
    sup_checkin(sup_id);                                // alive, even when idle
    if (got != pdPASS) continue;                        // timeout: nothing to do
    if (m.kind == MSG_CALL) { run_call(); continue; }   // a job from another task (section 7)
    tail_push(&m.r);                                    // RAM ring of the last 8
    if (mounted && file_open) append(&m.r);             // the file
}
```

It is the "wake-up = a blocking call returning" pattern from [10-task-function-lifecycle.md](10-task-function-lifecycle.md): wake on a message, or once a second so the check-in still happens.

### 4.4 `append` ([storage_task.c:148](../../app/storage/storage_task.c#L148))

1. Build the JSON line into a local buffer and add `'\n'`.
2. `f_write`: copies into the FatFs RAM window only (section 2).
3. Count `lines` and `unsynced`.
4. Every **16th** line (`STORAGE_SYNC_EVERY`): `f_sync`, then `rotate_if_needed()`.

---

## 5. Why 16 Lines? What `f_sync` Does, Down to the Chip

### 5.1 What is `f_sync` for?

After `f_write`, your lines exist **only in the RAM window**. If power fails now, they are gone. `f_sync` makes the file **durable and consistent** on the chip: it flushes the data and also updates the **directory entry** (the new file size). Without that, after a reset the file would still show its old size and the new lines would be invisible.

### 5.2 The trace of one `f_sync` (FatFs `FF_FS_TINY 1`, FAT with one FAT copy)

```text
storage_task: f_sync(&file)                                      ff.c:4218
 │  file was modified (FA_MODIFIED set by f_write)
 ├─ move_window(fs, fp->dir_sect)                                ff.c:1079
 │    ├─ sync_window(fs): window is dirty (it holds the data sector with the new lines)
 │    │    └─ disk_write(window -> data sector)                  diskio.c:53
 │    │         ├─ w25q_sector_erase(base)         06h, 20h+addr, poll 05h   (up to 400 ms)
 │    │         └─ 16 x w25q_page_program(256 B)   06h, 02h+addr+data, poll  (up to 3 ms each)
 │    └─ disk_read(directory sector) -> into the window          w25q_read: 03h+addr, 4096 bytes
 ├─ edit the directory entry in RAM: new file size, start cluster, modified time
 ├─ fs->wflag = 1
 └─ sync_fs(fs)                                                 ff.c:1110
      ├─ sync_window(fs)
      │    └─ disk_write(window -> directory sector)            erase + 16 page programs again
      └─ disk_ioctl(CTRL_SYNC)                                  ff.c:1145; returns OK, because
                                                                 every write is already complete
```

Each `disk_write` is `06h` (write enable), erase, then 16 programs, and each of those commands is followed by status polling (`w25q_wait_ready`). Every flash command goes through `cmd()` ([w25q.c:37](../../drivers/w25q/w25q.c#L37)): take the `/SPI2/` bus mutex, select chip PB1, write the command bytes, read any reply bytes, deselect, release. (The ENC28J60 Ethernet chip shares the same SPI2 bus, hence the mutex.)

**So one `f_sync` costs at least two full 4 KB sector rewrites** (the data sector plus the directory sector), and more if the file also grew into a new cluster (a FAT sector update). With the datasheet limits above, that is up to roughly 0.8 s of flash time.

### 5.3 Why 16 and not 1 or "never"?

| Sync policy | Flash wear | If power fails |
|---|---|---|
| Every line | Worst: 2+ sector erases per line | lose almost nothing |
| **Every 16 lines** (this code) | 16x fewer | lose up to **15 lines** |
| Never (only on close) | Best | lose everything since the file was opened |

The code comment says `f_sync after this many lines (flash wear)`. The number 16 is a chosen compromise, not a hardware constant.

### 5.4 Wear arithmetic (my estimate, assumptions stated)

Assumptions: sensor at its default 2 s, the typical 100,000-cycle erase endurance, and no wear levelling (FAT has none). The directory entry lives in a **fixed sector** that is rewritten on **every sync**:

```text
one sync per 16 lines = 32 s
100 000 erase cycles x 32 s = 3.2 million s, about 37 days
```

So the directory sector is the likely first thing to wear out, and it would happen within weeks of continuous running at this setting, not years. If long life matters, options are a larger sync interval (or a time-based sync), a slower sensor interval, or a flash file system with wear levelling (for example littlefs). This is flagged as a design point to check, not a measured fact. It is moot until the driver is implemented and the chip's real endurance figure is confirmed.

---

## 6. What Is Rotation (`rotate_if_needed`)?

A log that only ever grows will eventually fill the chip, and FAT cannot delete from the **front** of a file. Rotation is the simple fix: **when the file gets big, start a new one and keep one old copy**. ([storage_task.c:111](../../app/storage/storage_task.c#L111))

```c
if (f_size(&file) < STORAGE_MAX_BYTES) return;     // under 256 KB: nothing to do
f_close(&file);                                    // close the full file
f_unlink("READINGS.OLD");                          // delete the previous old copy
f_rename("READINGS.LOG", "READINGS.OLD");          // current log becomes the old one
open_log();                                        // start a fresh, empty READINGS.LOG
```

Before and after:

```text
before:  READINGS.OLD (older, 256 KB)   READINGS.LOG (full, 256 KB)
after:   READINGS.OLD (the full log)    READINGS.LOG (new, empty)    <- the oldest data is gone
```

- **At most two files** exist, so flash use is bounded to about 512 KB.
- A line is roughly 55 bytes, so 256 KB is roughly 4,500 lines, about 2.5 hours at 2 s per reading. The two files together hold about 5 hours of history.
- **It is checked only after a sync**, so the file can run over 256 KB by up to 16 lines. That does no harm.
- Rotation is cheap compared with writing: no data is copied, only directory entries change.

---

## 7. `storage_call` and `run_call`, Simplified

### 7.1 The problem they solve

FatFs here is built **without locks** (`FF_FS_REENTRANT 0`). If two tasks called FatFs at the same time, they would corrupt its single RAM window. So the rule is: **only the storage task may call FatFs.** But the OTA task also needs the file system. `storage_call` lets another task say: *"please run this function for me, in your task, and give me the answer."*

### 7.2 An everyday picture

Think of a bank with **one teller** (the storage task) who is the only person allowed into the vault (FatFs).

- The **inbox tray** is the queue. The app task drops readings into it. A "do a job" slip goes into the **same tray**, so the teller works through one pile in order.
- The **notice board** holds the job details (`call_fn`, `call_arg`, `call_state`, `call_result`). There is only one board, so only one customer may use it at a time.
- **`call_lock`** is the **pen for the notice board.** Only the customer holding it may write on the board. Others wait for it.
- **`call_done`** is a **doorbell** the customer waits at. The teller presses it when the job is finished.
- **`call_state`** is a note on the board saying where the job is: waiting, being done, finished or cancelled.

### 7.3 The five variables

| Variable | Type | Role |
|---|---|---|
| `call_lock` | mutex | Only one `storage_call` at a time ("the pen") |
| `call_done` | binary semaphore | "The job has finished" signal ("the doorbell"). Starts empty. `give` rings it, `take` waits until it rings and then clears it. |
| `call_fn`, `call_arg` | function + argument | The job to run |
| `call_result` | `int32_t` | The job's return value |
| `call_state` | `IDLE, PENDING, RUNNING, DONE, CANCELLED` | Where the job is |

### 7.4 The happy path, step by step

**Caller side (`storage_call`, any other task):**

1. Check that the queue exists, `fn` is not NULL and the scheduler is running.
2. **Take `call_lock`** (wait up to `timeout_ms`): "get the pen". If this times out, return `false`.
3. **Write the job on the board:** `call_fn = fn; call_arg = arg; call_state = PENDING`.
4. **Put a `MSG_CALL` slip in the tray** (the queue).
5. **Take `call_done`**, which means "wait at the doorbell" (up to `timeout_ms`).
6. When it rings: `ok = true`, copy `call_result` into `*result`, set the state back to `IDLE`, **give back `call_lock`**, return `true`.

**Teller side (`run_call`, in the storage task):**

The loop pulls the `MSG_CALL` slip and calls `run_call()` ([storage_task.c:172](../../app/storage/storage_task.c#L172)):

```c
enter critical section
    run = (call_state == PENDING);        // still wanted?
    if (run) call_state = RUNNING;        // claim it
exit critical section
if (run) {
    call_result = call_fn(call_arg);      // do the job (FatFs calls happen HERE, in the storage task)
    call_state = DONE;
    give(call_done);                      // ring the doorbell
}
```

So **`run_call` = "pick up the job on the notice board and run it, unless the customer already gave up."**

```mermaid
sequenceDiagram
    participant C as Caller (e.g. OTA task)
    participant Q as queue
    participant S as storage_task

    C->>C: take call_lock (get the pen)
    C->>C: board = {fn, arg}, state = PENDING
    C->>Q: send MSG_CALL
    C->>C: take call_done (wait at the doorbell)
    Q-->>S: MSG_CALL arrives
    S->>S: run_call(): PENDING -> RUNNING
    S->>S: result = fn(arg)
    S->>S: state = DONE, give call_done
    S-->>C: doorbell rings
    C->>C: read result, state = IDLE, give call_lock
```

### 7.5 The timeout case (why it looks complicated)

The caller will not wait forever. If the doorbell has not rung after `timeout_ms`, there are exactly two possibilities, and they must be told apart without a race:

| When the caller gives up | State at that moment | What the caller does |
|---|---|---|
| The teller **has not started** the job yet | `PENDING` | Set the state to `CANCELLED`, return `false`. `run_call` will see `CANCELLED` later and skip the job, so it **never runs**. |
| The teller **already started** it | `RUNNING` | **Wait for the doorbell with no limit** (`portMAX_DELAY`), then return `true`. A started FatFs call cannot be safely abandoned halfway. (The comment says it is bounded by the W25Q driver timeouts.) |

The check "is it still PENDING?" and the claim "make it RUNNING" both happen inside a **critical section** (interrupts and task switches off for a moment). That guarantees exactly one of the two wins: either the caller cancels, or the teller starts. Never both.

At the end, if the state is not `CANCELLED`, it is reset to `IDLE`. A cancelled job leaves `CANCELLED` in place so the leftover `MSG_CALL` slip, still in the queue, is recognised and skipped.

### 7.6 Why no deadlock between the semaphores

The two semaphores have different jobs:

- `call_lock` is held for the **whole** `storage_call`. It keeps other callers out of the notice board.
- `call_done` is used only to wake the **one** caller that holds the lock.

Since only one caller is ever waiting on `call_done`, one `give` always matches one `take`.

---

## 8. Reading the Data Back (`GET /log`)

`get_history` ([storage_task.c:74](../../app/storage/storage_task.c#L74)) is the handler for the registry key `history`. It runs in the **caller's** task (HTTP or serial), not in the storage task. It copies the ring of the last 8 readings under a critical section and writes JSON from the copy. It reports `persisted` (mounted or not), the total `lines`, and the records oldest first. It never touches FatFs, so slow flash cannot slow an HTTP response.

---

## 9. Cheat Sheet

| Piece | Runs in | Purpose |
|---|---|---|
| `storage_submit` | app task | Non-blocking copy into the queue. Drops the reading if full. |
| `mount()` | storage task, once | Probe chip, mount, format if blank, open the log. **Fails today** (driver data path not written). |
| Loop | storage task | Wait on the queue (1 s timeout), check in, handle a reading or a job. |
| `tail_push` | storage task | RAM ring of the last 8, always updated. |
| `append` | storage task | One JSON line per reading; `f_write` = RAM only; `f_sync` every 16. |
| `f_sync` | storage task | Flush data sector + directory entry: at least 2 x (erase 4 KB + 16 page programs). |
| `rotate_if_needed` | storage task | At 256 KB: delete `.OLD`, rename `.LOG` to `.OLD`, start a new `.LOG`. |
| `storage_call` | any other task | Ask the storage task to run a function. One at a time (`call_lock`). |
| `run_call` | storage task | Run the pending job unless the caller already cancelled it. |
| `get_history` | HTTP/serial task | Reads the RAM ring only. |

| Flash fact | Rule |
|---|---|
| Program | 1 to 0 only, max 256 B per page command, never across a page boundary |
| Erase | Whole 4 KB sector, back to `FFh`, limited cycles (about 100k typical) |
| Change anything in a sector | Erase it, then program all 16 pages again |
| Every program/erase | `06h` write enable, command, poll status `05h` until not BUSY |

---

## 10. Related Reading

- [12-supervisor-task.md](12-supervisor-task.md): the check-in and window rules behind the 30 s storage window.
- [10-task-function-lifecycle.md](10-task-function-lifecycle.md): why the loop blocks on the queue.
- [03-app-io-module.md](03-app-io-module.md): the `/SPI2/` bus and mutex the flash driver uses.
- [steps/16-fatfs.md](../steps/16-fatfs.md): the step note for FatFs on the W25Q.
- [steps/15-w25q.md](../steps/15-w25q.md): the W25Q driver step and the mentee data-path task.
