# Low-Level Module Reference (`app/` Code-Level Dossiers)

This folder contains the **code-level decode** of the eight core `app/` modules—prepared as the technical foundation for turning Eco-Connect Gateway into a multi-part technical article series (Substack).

Each dossier follows the exact same three-part structure:
1. **Function Categories & Internal Flows** — file-by-file breakdown of functions, state machines, buffers, and invariants.
2. **Interactions with Other Modules** — inbound/outbound module boundaries and data contracts.
3. **FreeRTOS as the Backbone** — tasks, priorities, queues, semaphores, mutexes, critical sections, and scheduler-state rules.

---

## Module Index

| Module | Dossier | Pure C or RTOS-Coupled | Primary FreeRTOS Primitives |
|---|---|---|---|
| `app/io/` | [app-io.md](app-io.md) | Split (`io_core.c` + modes host-tested with stubs; `io_uart/spi/i2c` STM32F4) | `StaticQueue`, `StaticSemaphore` (binary + mutex w/ priority inheritance), `vTaskSuspendAll`, `taskENTER_CRITICAL`, `xTaskGetSchedulerState` |
| `app/json/` | [app-json.md](app-json.md) | **Pure C** (73 host checks) | None (stack/static caller buffers; thread-safe by non-shared state) |
| `app/log/` | [app-log.md](app-log.md) | RTOS task + non-blocking queue | `xTaskCreateStatic` (`log`, prio 1), `StaticQueue` (`16 x 122 B`, 0-tick drop on full), `xTaskGetSchedulerState` |
| `app/mqtt/` | [app-mqtt.md](app-mqtt.md) | RTOS task + lwIP `netconn` (`DEMO=mqtt`) | `xTaskCreateStatic` (`mqtt`, prio 2), `vTaskDelay`, `xTaskGetTickCount`, 30 s supervisor window |
| `app/ota/` | [app-ota.md](app-ota.md) | Split (Pure-C `crc32/reasm/fsm/http_msg` [206 checks] + `ota_task`) | `xTaskCreateStatic` (`ota`, prio 2), `StaticQueue` (`4` cmds), `taskENTER_CRITICAL` snapshot, `storage_call()` RPC |
| `app/proto/` | [app-proto.md](app-proto.md) | Split (Pure-C `serial_protocol` [51 checks] + `proto_task`) | `xTaskCreateStatic` (`proto`, prio 2), blocks on `/UART1/` circular-buffer binary semaphore |
| `app/registry/` | [app-registry.md](app-registry.md) | Split (Pure-C `registry.c` [74 checks] + `commands.c`) | Read-only after `commands_init()`; calls `xTaskGetTickCount()`, `xPortGetFreeHeapSize()`, `xPortGetMinimumEverFreeHeapSize()` |
| `app/storage/` | [app-storage.md](app-storage.md) | RTOS Actor task + FatFs | `xTaskCreateStatic` (`storage`, prio 1), `StaticQueue` (`8` items), `call_lock` Mutex + `call_done` Binary Semaphore, `taskENTER_CRITICAL` |

---

## FreeRTOS Backbone Map Across These 8 Modules

```mermaid
flowchart TB
    subgraph PRIO5["Prio 5..6 (Interrupt-Driven / Timer)"]
        TMR["Tmr Svc (prio 6)<br/>sample timer"]
        ENCRX["enc_rx (prio 5)<br/>ethernetif_enc28j60"]
    end

    subgraph PRIO3_4["Prio 3..4 (Core Stack & Data Path)"]
        TCPIP["tcpip (prio 4)<br/>lwIP core"]
        SENS["sensor (prio 3)"]
        APP["app (prio 3)"]
    end

    subgraph PRIO2["Prio 2 (Clients & Demos)"]
        HTTP["http (prio 2)"]
        PROTO["proto (prio 2) — app/proto"]
        MQTT["mqtt (prio 2) — app/mqtt"]
        OTA["ota (prio 2) — app/ota"]
    end

    subgraph PRIO1["Prio 1 (Background Actors & Watchdog)"]
        STO["storage (prio 1) — app/storage"]
        LOG["log (prio 1) — app/log"]
        SUP["sup (prio 1) — supervisor + FSM"]
    end

    SENS -- "readings queue (8)" --> APP
    APP -- "storage queue (8)" --> STO
    OTA -- "storage_call() RPC<br/>(call_lock + MSG_CALL + call_done)" --> STO
    HTTP & PROTO --> REG["app/registry (immutable table)"] --> JSON["app/json (pure C)"]
    STO & ENCRX & TCPIP -- "/SPI2/ Zero-Copy Mutex<br/>(app/io priority inheritance)" --> SPI2["SPI2 Bus"]
    PROTO -- "/UART1/ Circ Buf Sem" --> IO["app/io"]
    LOG -- "/UART2/ Char Queue (512)" --> IO
```
