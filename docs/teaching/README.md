# Eco-Connect Gateway — Training & Code Walkthrough Guide

This folder contains structured teaching notes for walking trainees through the **Eco-Connect Gateway** firmware (`NUCLEO-F411RE`, STM32F411RE, Cortex-M4F @ 100 MHz, 512 KB flash / 128 KB RAM).

Every module covered here is grounded directly in this repository: pure-C modules (`app/json/`, `app/proto/serial_protocol.c`) run both on the target MCU and in host unit tests (`make test`), while hardware and OS-coupled layers (`app/io/`, `middleware/lwip_port/`, `third_party/`) show how static-first embedded firmware stays modular, deterministic, and testable.

---

## Recommended Session Agenda

| # | Topic | Document | Suggested Focus |
|---|---|---|---|
| 0 | **End-to-End Code Flow** | [06-end-to-end-code-flow.md](06-end-to-end-code-flow.md) | Boot sequence, sensor-to-storage pipeline, HTTP/serial convergence on registry, shared SPI2 lock, supervisor FSM |
| 1 | **JSON Module (`app/json/`)** | [01-json-module.md](01-json-module.md) | Heap-free writer state machine, zero-copy flat parser, fixed-point formatting, host tests |
| 2 | **Serial Protocol (`app/proto/`)** | [02-serial-protocol.md](02-serial-protocol.md) | Two-layer framing (`$...*CS`), escaping, byte-by-byte streaming FSM, `proto_task` & registry bridge |
| 3 | **Peripheral IO Layer (`app/io/`)** | [03-app-io-module.md](03-app-io-module.md) | `io_open/read/write/ioctl`, X-macro board table, 4 transfer modes, shared `/SPI2/` lock, host stubs |
| 4 | **Third-Party Libraries (`third_party/`)** | [04-third-party-libraries.md](04-third-party-libraries.md) | Unmodified vendoring rule, CMSIS, STM32F4 HAL, FreeRTOS (`heap_4` + static), FatFs, coreMQTT |
| 5 | **lwIP Architecture (`third_party/lwip/` & `middleware/lwip_port/`)** | [05-lwip-architecture.md](05-lwip-architecture.md) | `NO_SYS=0` & `tcpip` thread, core locking, `pbuf` pools vs heap, ENC28J60 `netif`, `netconn` API |
| 6 | **FreeRTOS `tasks.c`: Generic Internals & APIs (V11.1.0)** | [07-freertos-tasks-generic.md](07-freertos-tasks-generic.md) | TCB anatomy, task state lists, $O(1)$ priority selection, tick/PendSV flow, full categorized API reference |
| 7 | **FreeRTOS APIs in Eco-Connect (By File & Task)** | [08-freertos-eco-connect-apis.md](08-freertos-eco-connect-apis.md) | Exact `tasks.c` & kernel APIs used per file/task, `FreeRTOSConfig.h` rationale, static vs `heap_4` split |
| 8 | **Core Files Breakdown: FreeRTOS & lwIP** | [09-freertos-and-lwip-core-files.md](09-freertos-and-lwip-core-files.md) | Core vs. optional vs. port/config files wired in `Makefile` for FreeRTOS V11.1.0 and lwIP 2.2.0 |
| 8b | **How a Task Function Runs (creation, wake-up, `for (;;)`)** | [10-task-function-lifecycle.md](10-task-function-lifecycle.md) | Task function entered once, preamble runs once, wake-up = blocking call returning, worked example `echo_task` |
| 8c | **How a Task Function Runs: Generic Version** | [11-task-function-lifecycle-generic.md](11-task-function-lifecycle-generic.md) | Same lesson with no project code: generic pseudocode, blocking-call table, common mistakes |
| 8d | **Supervisor Task (`app/core/supervisor.c`)** | [12-supervisor-task.md](12-supervisor-task.md) | FSM instance, event loop, check-ins (`now`/`last`/`window_ms`), tcpip probe via lwIP callback, watchdog feeding, the `last > now` race (fixed, `tests/test_supervisor.c`) |
| 8e | **Storage Task (`app/storage/`) with NOR flash + FatFs background** | [13-storage-task.md](13-storage-task.md) | Flash erase/program rules, FatFs window, JSON lines, `f_sync` trace to the chip, rotation, `storage_call`/`run_call`, driver data path not yet written |
| 8f | **FreeRTOS `Queue_t` as Semaphore & Mutex (`queue.c` + `tasks.c`)** | [14-queue-as-semaphore-and-mutex.md](14-queue-as-semaphore-and-mutex.md) | *(not yet reviewed)* `pcHead == NULL` mutex sentinel, `SemaphoreData_t` union, priority inheritance, timeout disinheritance, recursive mutexes, ISR rules |
| 8g | **mbedTLS Phase 1 Plan (`OTA_VERIFY_SHA256` & TLS Roadmap)** | [15-mbedtls-phase1-plan.md](15-mbedtls-phase1-plan.md) | **superseded** by Mbed TLS 4.1.2 signed OTA ([demos/ota.md](../demos/ota.md)); history only. Minimal `mbedtls_config.h`, subset vendoring into `third_party/mbedtls/`, SHA-256 wrapper plan, Stage 1A→2B teaching roadmap |
| 8h | **Content Engine & FreeRTOS Ecosystem Plan (decisions log)** | [16-content-and-ecosystem-plan.md](16-content-and-ecosystem-plan.md) | Decisions (public repo, channels, books in 4 languages, courses), story rule, verified FreeRTOS LTS 202604 library table, series A-F, batches, raw-material format, Doxygen method, on-board test list, next actions |
| 8i | **Session Guide: BSP, HTTP + JSON, Serial Demo (2 h)** | [17-session-guide-bsp-http-json-proto.md](17-session-guide-bsp-http-json-proto.md) | Preparation order, run sheet with timings, live commands, homework, next sessions, content mapping |
| 8j | **The BSP from First Principles (`bsp/`)** | [18-bsp-from-first-principles.md](18-bsp-from-first-principles.md) | Reset and vector table, linker script (VMA/LMA, `KEEP`), startup, clocks, SysTick vs TIM11, the BASEPRI window, NVIC priorities, IWDG, syscalls, boot order |
| 8k | **HTTP and JSON via the Registry** | [19-http-json-and-the-registry.md](19-http-json-and-the-registry.md) | Writer/parser, registry contract, `GET /temp` traced in 15 hops, `POST /interval`, every error answer (host-verified), buffer sizes |
| 8l | **Serial Protocol: the Second Door** | [20-serial-protocol-the-second-door.md](20-serial-protocol-the-second-door.md) | Frame and checksum by hand, protocol task, demo frames verified against the C encoder, `tools/proto_frame.py` |
| 8m | **Bug: a Slow HTTP Client Resets the Board** | [21-bug-slow-http-client-resets-the-board.md](21-bug-slow-http-client-resets-the-board.md) | Check-in only after `accept`, timeline, the fix (on branch `fix/http-deadline-netconn-write`, built, not run on a board), and the `netconn_write` + send-timeout trap in `tcp_echo.c` and `ota_http.c` |
| 8n | **Port to the NUCLEO-F767ZI (plan)** | [22-porting-to-nucleo-f767zi.md](22-porting-to-nucleo-f767zi.md) | Pin conflicts with the RMII PHY, two-phase plan, file-by-file changes, Cortex-M7 topics, [to check] list |
| 8o | **SQLite: Should We? (decision note)** | [23-sqlite-should-we.md](23-sqlite-should-we.md) | Footprint vs flash, VFS/memsys5 port, NOR flash wear, LittleFS first |
| 8p | **The Fix in Plain Words, and the Reading Order** | [24-the-fix-in-plain-words-and-reading-order.md](24-the-fix-in-plain-words-and-reading-order.md) | "Note NN" = `docs/teaching/NN-*.md`; which branch to read on; notes 17-24 in order with the code files beside each; every change of the fix and why; the send-timeout correction; build results |
| 9 | **Low-Level Code Dossiers (`app/` Modules)** | [low-level/README.md](low-level/README.md) | Deep code-level decode of `app/io`, `json`, `log`, `mqtt`, `ota`, `proto`, `registry`, `storage` (Substack foundation) |

---

## How the Session Topics Connect

```mermaid
flowchart LR
    UART1["USART1 (PA9/PA10)<br/>RS-232 / USB-UART"] --> IO_U1["app/io/ (/UART1/)<br/>Circular Buffer RX + Polled TX"]
    IO_U1 --> PROTO["app/proto/<br/>Outer Frame + Inner Packet"]
    PROTO --> REG["app/registry/<br/>GET / SET Commands"]

    ETH["ENC28J60 on SPI2<br/>(Shared /SPI2/ Mutex)"] --> LWIP["lwIP 2.2.0<br/>tcpip thread + netif + netconn"]
    LWIP --> HTTP["app/http/<br/>HTTP :80 Server"]
    HTTP --> REG
    HTTP --> JSON_P["app/json/ Parser<br/>POST /interval body"]

    REG --> JSON_W["app/json/ Writer<br/>JSON Responses & Readings"]
    PROTO --> JSON_W
```

Key architectural themes to emphasize throughout the session:
1. **No `malloc` in application data paths:** `app/json/`, `app/proto/`, `app/io/`, and all application tasks/queues use static, bounded buffers. The only dynamic allocator (`FreeRTOS heap_4`, 16 KB) serves lwIP's OS objects (`tcpip` thread, mailboxes, semaphores) via `sys_arch.c`.
2. **Pure-C vs OS/HAL separation:** Modules with no RTOS or HAL dependency (`json_*`, `serial_protocol`, `registry`, `http_router`, `gateway_fsm`) compile both with `arm-none-eabi-gcc` for the STM32F411RE and with host `gcc` for instant unit testing.
3. **Configuration stays out of `third_party/`:** Upstream libraries live unmodified in `third_party/`, while all project configuration headers sit in `app/`, `bsp/`, and `middleware/`.

---

## Live Demo Command Cheat Sheet

Run host tests during the walkthrough (requires host `gcc` and `make`):

```sh
make test
```

Expected host test suites relevant to this session:
- `test_json` (73 checks) — writer, escaping, overflow stickiness, `jw_fixed2`, reading serialization, flat parser
- `test_serial_protocol` (51 checks) — checksum, inner codec, escaping, checksum symmetry, resync, overflow recovery
- `test_io` (394 checks) — path rules, `io_ioctl_check`, mode transitions, zero-copy mutex/ISR handoff, circular buffer, character queue, polled deadline

Build firmware (requires `arm-none-eabi-gcc` on `PATH`, or `.\build.ps1` on Windows):

```sh
make clean all              # Default firmware (static IP 192.168.1.50, simulated sensor)
make clean all DHCP=1       # Build with DHCP enabled
make clean all DEMO=plusio  # IO layer interactive demo task
make clean all DEMO=mqtt    # Adds coreMQTT + transport over lwIP netconn
```

---

## Reference Documents in `docs/`

- [Architecture Overview](../architecture.md)
- [Full Architecture & Design](../architecture-design.md)
- [IO Layer Reference](../io-layer.md)
- [Memory Budget](../memory-budget.md)
- [Third-Party Inventory](../../third_party/README.md)
