# Low-Level Code Decode: `app/log/` (Non-Blocking Multi-Module Logger)

**Files covered:** [log.h](../../../app/log/log.h), [log.c](../../../app/log/log.c).

---

## 1. Function Categories & Internal Flows

### Category A — Initialization & Background Consumer ([log.c](../../../app/log/log.c))
- `log_init()`:
  1. Sets all `LOG_MOD_COUNT` entries in `mod_level[]` to `LOG_DEFAULT_LEVEL` (`LOG_LVL_INFO`).
  2. Calls `io_open("/UART2/", 0U)` (shares the singleton handle opened by `main.c`).
  3. Creates static queue `q` (`LOG_QUEUE_DEPTH = 16` $\times$ `sizeof(log_line_t)` = `16 * 122 B = 1,952 B`).
  4. Registers `"log"` with the supervisor (`3000 ms` window) and spawns `log_task` (`256` words stack, priority `tskIDLE_PRIORITY + 1`).
- `log_task(arg)`:
  - Infinite loop: `xQueueReceive(q, &line, pdMS_TO_TICKS(1000U))`.
  - If a line arrived, writes `line.text` (`line.len` bytes) via `io_write(con, ...)` (which in `IO_MODE_CHAR_QUEUE` copies into the 512-byte `/UART2/` TX queue and kicks `USART2` `TXEIE`).
  - Calls `sup_checkin(sup_id)` at least every 1000 ms even when no logs arrive.

### Category B — Formatting & Non-Blocking Producer
- `LOG_E(...)`, `LOG_W(...)`, `LOG_I(...)`, `LOG_D(...)` macros expand to `log_write(LOG_TAG, lvl, ...)`.
- `log_write(mod, lvl, fmt, ...)`:
  1. **Fast level filter:** Immediately returns if `lvl == LOG_LVL_NONE || lvl > mod_level[mod]` (saves formatting CPU when `DEBUG` is off).
  2. **Caller-stack formatting:** Formats `"[L][module] "` + `vsnprintf(...)` into a local `log_line_t line` (`LOG_LINE_MAX = 120` bytes) on the **calling task's stack**, clamping at `117` bytes to guarantee `"\r\n\0"` fits.
  3. **Dual-phase dispatch:**
     - If `xTaskGetSchedulerState() != taskSCHEDULER_RUNNING`: writes directly via `io_write(con, ...)` (polled mode during early `main()`).
     - Otherwise: calls `xQueueSend(q, &line, 0)` (**0-tick timeout**). If the 16-line queue is full, increments `dropped++` and returns immediately so a log burst never blocks a high-priority task (`enc_rx`, `tcpip`, `sensor`, `app`).

### Category C — X-Macro Module Registry & Runtime Level Control
- `LOG_MODULES(X)` in [log.h](../../../app/log/log.h) defines both `enum log_module_t` (`LOG_MOD_MAIN`, `HB`, `SPI`, `ENC`, `NET`, `SENSOR`, `APP`, `PROTO`, `HTTP`, `W25Q`, `FS`, `FSM`, `SUP`, plus `DEMO` when `APP_DEMO=1`) and `mod_names[]` in [log.c](../../../app/log/log.c).
- `log_set_level()`, `log_get_level()`, `log_module_name()`, `log_module_from_name()`, `log_dropped()`.

---

## 2. Interactions with Other Modules

```mermaid
flowchart LR
    CALLERS["Every task (main, hb, spi, enc, net, sensor,<br/>app, proto, http, w25q, fs, fsm, sup, demo)"] -- "LOG_x(...)<br/>formats on caller stack" --> Q["log_write()<br/>static queue (16 x 122 B)"]
    Q --> LT["log_task (prio 1)"]
    LT -- "io_write(/UART2/)" --> IO["app/io/io_uart.c<br/>512 B TX char queue -> USART2"]
    CMD["app/registry/commands.c<br/>GET/SET log, GET status (log_dropped)"] <--> LVL["mod_level[] & dropped"]
    SUP["app/core/supervisor.c"] <--> LT
```

- **Not ISR-safe:** Header explicitly forbids calling `LOG_x` from an ISR (`vsnprintf` stack cost + non-`FromISR` queue API). Faults inside ISRs or hooks use `io_panic_puts()`.
- **Stack cost note:** Tasks that call `LOG_x` reserve ~1 KB stack to cover newlib's `vsnprintf` + 122-byte `log_line_t`.

---

## 3. FreeRTOS as the Backbone

- **Priority design (`tskIDLE_PRIORITY + 1`):** `log_task` sits at the lowest application priority alongside `storage`, `hb`, and `sup`. Data-path tasks (`enc_rx` 5, `tcpip` 4, `sensor`/`app` 3, `http`/`proto` 2) always preempt console printing.
- **Zero-wait producer (`xQueueSend(..., 0)`):** Decouples real-time tasks from 115200-baud UART speed (~11.5 KB/s = ~10 ms per 120-char line).
- **Scheduler state awareness:** `xTaskGetSchedulerState() != taskSCHEDULER_RUNNING` seamlessly transitions from synchronous boot logging in `main()` to asynchronous queued logging once `vTaskStartScheduler()` runs.
- **Two-stage buffering:** `log_task` drains the 16-entry `log_line_t` queue into `/UART2/`'s 512-byte character queue, so `log_task` only blocks if >512 bytes are already pending in `USART2` TX.

---

## Substack Code-Level Deep-Dive Angles
- **Why `log_write()` formats on the *caller's* stack with a 0-tick drop policy:** Guarantees bounded latency for `sensor`/`app`/`tcpip` even if a caller floods `LOG_D`, and exposes `log_dropped` in `GET /status`.
- **Two-stage boot transition:** How a 3-line check on `xTaskGetSchedulerState()` makes the exact same `LOG_I()` macro work both before `vTaskStartScheduler()` and during preemptive multitasking.
