# 08 — FreeRTOS APIs Used in Eco-Connect Gateway (By File & Task)

> **Kernel Version:** **FreeRTOS-Kernel `V11.1.0`** ([third_party/freertos/](../../third_party/freertos/)), GCC `ARM_CM4F` port + `heap_4.c`, configured in [app/FreeRTOSConfig.h](../../app/FreeRTOSConfig.h).

This document is the **project-specific companion** to [07-freertos-tasks-generic.md](07-freertos-tasks-generic.md). It lists every FreeRTOS API actually used by Eco-Connect—organized **per source file and task**—and shows why certain APIs are intentionally *not* used in our application code.

---

## 1. Eco-Connect FreeRTOS Configuration Summary (`app/FreeRTOSConfig.h`)

- **Memory model:** `configSUPPORT_STATIC_ALLOCATION = 1` + `configKERNEL_PROVIDED_STATIC_MEMORY = 1` (Idle and Timer tasks use kernel-provided static RAM; every application task, queue, timer, and semaphore is statically allocated). `configSUPPORT_DYNAMIC_ALLOCATION = 1` with `heap_4` (`16 KB`) is kept enabled **only** for lwIP's `sys_arch.c`.
- **Priority & Tick:** `configTICK_RATE_HZ = 1000U` (1 ms), `configMAX_PRIORITIES = 7` (0..6), `configUSE_PREEMPTION = 1`, `configUSE_TIME_SLICING = 1`, `configUSE_PORT_OPTIMISED_TASK_SELECTION = 1`.
- **Interrupt boundary:** `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY = 5` (only ISRs with NVIC priority `5..15` may call `*FromISR()` APIs).
- **`INCLUDE_*` flags enabled in `FreeRTOSConfig.h`:**
  - Used directly by Eco-Connect: `INCLUDE_vTaskDelay`, `INCLUDE_xTaskDelayUntil`, `INCLUDE_xTaskGetSchedulerState`, `INCLUDE_xTaskGetCurrentTaskHandle`, `INCLUDE_uxTaskGetStackHighWaterMark`, `INCLUDE_vTaskSuspend` (used by `io_core.c` via `vTaskSuspendAll`, and required by lwIP `sys_arch.c`).
  - Enabled for library/port/future compatibility: `INCLUDE_vTaskPrioritySet`, `INCLUDE_uxTaskPriorityGet`, `INCLUDE_vTaskDelete`, `INCLUDE_eTaskGetState`, `INCLUDE_xTimerPendFunctionCall`.
- **Safety hooks active:** `configCHECK_FOR_STACK_OVERFLOW = 2`, `configUSE_MALLOC_FAILED_HOOK = 1`, `configASSERT(x)` $\rightarrow$ `vAssertCalled()`.

---

## 2. Quick Map: Which `tasks.c` APIs Does Eco-Connect Use?

| Category | Used in Eco-Connect (`app/`, `drivers/`, `middleware/lwip_port/`) | Used by lwIP `sys_arch.c` Only | Intentionally Unused in Eco-Connect |
|---|---|---|---|
| **Creation** | `xTaskCreateStatic` | `xTaskCreate` | `xTaskCreateRestricted*`, `*AffinitySet` |
| **Deletion** | — | — | `vTaskDelete` (all tasks live forever) |
| **Delay / Timing** | `vTaskDelay`, `xTaskDelayUntil`, `xTaskGetTickCount`, `pdMS_TO_TICKS` | `vTaskDelay`, `xTaskGetTickCount` | `xTaskAbortDelay`, `vTaskStepTick` |
| **Suspend / Resume** | `vTaskSuspendAll`, `xTaskResumeAll` (only in `io_core.c`) | — | `vTaskSuspend`, `vTaskResume*` |
| **Notifications** | `xTaskNotifyGive`, `vTaskNotifyGiveFromISR`, `ulTaskNotifyTake` | — | `xTaskNotifyWait*`, `*Indexed` |
| **Critical / IRQ** | `taskENTER_CRITICAL`, `taskEXIT_CRITICAL`, `taskDISABLE_INTERRUPTS`, `portYIELD_FROM_ISR` | `taskENTER_CRITICAL`, `taskEXIT_CRITICAL` | `taskENTER_CRITICAL_FROM_ISR` |
| **Inspection** | `xTaskGetSchedulerState`, `xTaskGetCurrentTaskHandle`, `uxTaskGetStackHighWaterMark` | `xTaskGetCurrentTaskHandle` | `vTaskList*`, `uxTaskGetSystemState`, `eTaskGetState` |
| **Hooks & TLS** | `vApplicationStackOverflowHook`, `vApplicationMallocFailedHook`, `vAssertCalled` | `vTaskSet/pvTaskGetThreadLocalStoragePointer` (if `NETCONN_SEM_PER_THREAD`) | `vApplicationIdleHook`, `vApplicationTickHook`, Task Tags |

*(Non-`tasks.c` FreeRTOS APIs used alongside them: Static Queues `queue.c`, Static Binary Semaphores & Mutexes `semphr.h`/`queue.c`, Static Software Timers `timers.c`, and `heap_4` queries `xPortGetFreeHeapSize` / `xPortGetMinimumEverFreeHeapSize`.)*

---

## 3. Detailed Inventory by File & Task

### 3.1 Boot, Hooks & Fault Handlers
| File | Task / Role | `tasks.c` APIs Used | Other FreeRTOS APIs | Why / Context |
|---|---|---|---|---|
| [app/main.c](../../app/main.c) | Entry point | `vTaskStartScheduler()` | — | Hands CPU to FreeRTOS after creating all static tasks/queues. |
| [app/rtos_hooks.c](../../app/rtos_hooks.c) | Kernel fault hooks | `taskDISABLE_INTERRUPTS()`, `vApplicationStackOverflowHook()`, `vApplicationMallocFailedHook()`, `vAssertCalled()` | — | Prints fault reason via `io_panic_puts()` and halts for IWDG reset. |
| [middleware/lwip_port/port_misc.c](../../middleware/lwip_port/port_misc.c) | lwIP assert hook | `taskDISABLE_INTERRUPTS()` | — | Stops interrupts in `lwip_port_assert()` before infinite loop. |

### 3.2 Core Application Tasks (`app/`)
| File | Task Name & Prio | `tasks.c` APIs Used | Queues / Semaphores / Timers / Heap | Why / Context |
|---|---|---|---|---|
| [app/core/supervisor.c](../../app/core/supervisor.c) | `sup` (`prio 1`) | `xTaskCreateStatic()`, `xTaskGetTickCount()`, `taskENTER_CRITICAL()`, `taskEXIT_CRITICAL()` | `xQueueCreateStatic()`, `xQueueSend()`, `xQueueReceive()` | Protects `sup_register()` table; timestamps check-ins; drains FSM event queue every 250 ms. |
| [app/sensor/sensor_task.c](../../app/sensor/sensor_task.c) | `sensor` (`prio 3`) | `xTaskCreateStatic()`, `xTaskNotifyGive()`, `ulTaskNotifyTake()`, `xTaskGetTickCount()` | `xQueueCreateStatic()`, `vQueueAddToRegistry()`, `xQueueSend()`, `xQueueReceive()`, `xTimerCreateStatic()`, `xTimerStart()`, `xTimerChangePeriod()` | Timer callback notifies `sensor_task` (`xTaskNotifyGive`); task waits up to 1 s (`ulTaskNotifyTake`) so it still checks in with `sup`; `push_newest()` drops oldest item if queue full. |
| [app/core/app_task.c](../../app/core/app_task.c) | `app` (`prio 3`) | `xTaskCreateStatic()`, `taskENTER_CRITICAL()`, `taskEXIT_CRITICAL()` | `xQueueReceive()` | Waits 1 s max on `readings` queue; copies 20-byte `latest` reading under critical section. |
| [app/storage/storage_task.c](../../app/storage/storage_task.c) | `storage` (`prio 1`) | `xTaskCreateStatic()`, `xTaskGetSchedulerState()`, `taskENTER_CRITICAL()`, `taskEXIT_CRITICAL()` | `xQueueCreateStatic()`, `xQueueSend()`, `xQueueReceive()`, `xSemaphoreCreateMutexStatic()`, `xSemaphoreCreateBinaryStatic()`, `xSemaphoreTake()`, `xSemaphoreGive()` | Guards `tail[]` ring & `storage_call()` state transitions; `call_lock` mutex + `call_done` binary semaphore synchronize cross-task FatFs jobs. |
| [app/log/log.c](../../app/log/log.c) | `log` (`prio 1`) | `xTaskCreateStatic()`, `xTaskGetSchedulerState()` | `xQueueCreateStatic()`, `xQueueSend()`, `xQueueReceive()` | Writes polled before scheduler starts; queues formatted lines afterwards (`0`-tick non-blocking send). |
| [app/proto/proto_task.c](../../app/proto/proto_task.c) | `proto` (`prio 2`) | `xTaskCreateStatic()` | — *(delegates blocking RX to `app/io/`)* | Reads `/UART1/` with 1000 ms RX timeout for supervisor check-in. |
| [app/http/http_server.c](../../app/http/http_server.c) | `http` (`prio 2`) | `xTaskCreateStatic()`, `vTaskDelay()` | — *(uses lwIP `netconn`)* | Polls `net_stack_ready()` every 100 ms at boot; parks cleanly with `vTaskDelay(1000 ms)` if bind fails. |
| [app/task_heartbeat.c](../../app/task_heartbeat.c) | `hb` (`prio 1`) | `xTaskCreateStatic()`, `xTaskGetTickCount()`, `xTaskDelayUntil()`, `vTaskDelay()` | — | `xTaskDelayUntil()` keeps 500 ms (or 100 ms in `FAULT`) blink period drift-free. |
| [app/registry/commands.c](../../app/registry/commands.c) | *(called by `http` / `proto`)* | `xTaskGetTickCount()` | `xPortGetFreeHeapSize()`, `xPortGetMinimumEverFreeHeapSize()` | Reports `uptime_ms`, `heap_free`, and `heap_min` (`heap_4` telemetry) in `GET /status`. |

### 3.3 Peripheral IO Layer (`app/io/`)
| File | Role | `tasks.c` APIs Used | Queues / Semaphores | Why / Context |
|---|---|---|---|---|
| [app/io/io_core.c](../../app/io/io_core.c) | Core dispatch | `xTaskGetSchedulerState()`, `vTaskSuspendAll()`, `xTaskResumeAll()`, `taskENTER_CRITICAL()`, `taskEXIT_CRITICAL()` | — | `vTaskSuspendAll()` prevents race if two tasks first-open the same peripheral simultaneously; critical section snapshots `io_stats_t`. |
| [app/io/io_uart.c](../../app/io/io_uart.c) | STM32F4 UART driver | `xTaskGetSchedulerState()`, `taskENTER_CRITICAL()`, `taskEXIT_CRITICAL()`, `portYIELD_FROM_ISR()` | — | Polled TX before scheduler runs; critical section around `USART->CR1` read-modify-write shared with ISR. |
| [app/io/io_mode_circ_buf.c](../../app/io/io_mode_circ_buf.c) | RX ring mode | `xTaskGetTickCount()`, `taskENTER_CRITICAL()`, `taskEXIT_CRITICAL()` | `xSemaphoreCreateBinaryStatic()`, `xSemaphoreTake()`, `xSemaphoreGiveFromISR()` | Binary semaphore wakes `io_cb_read()` when `USART1` ISR pushes a byte. |
| [app/io/io_mode_char_queue.c](../../app/io/io_mode_char_queue.c) | Char queue mode | `xTaskGetTickCount()`, `vTaskDelay()` | `xQueueCreateStatic()`, `xQueueReset()`, `xQueueSend()`, `xQueueReceive()`, `xQueueSendFromISR()`, `xQueueReceiveFromISR()`, `uxQueueMessagesWaiting()` | Used by `/UART2/` TX (`log_task`); `io_cq_wait_empty()` polls every 1 tick with `vTaskDelay(1)`. |
| [app/io/io_mode_zero_copy.c](../../app/io/io_mode_zero_copy.c) | Zero-copy / Bus lock | `xTaskGetSchedulerState()`, `xTaskGetCurrentTaskHandle()` | `xSemaphoreCreateMutexStatic()`, `xSemaphoreCreateBinaryStatic()`, `xSemaphoreTake()`, `xSemaphoreGive()`, `xSemaphoreGiveFromISR()` | Tracks `holder = xTaskGetCurrentTaskHandle()` to enforce `IO_ERR_NOT_OWNER`; uses Mutex for SPI/I2C (priority inheritance) and Binary Semaphore for UART TX ISR handoff. |

### 3.4 Device Drivers (`drivers/`) & Network Glue (`middleware/lwip_port/`)
| File | Task / Context | `tasks.c` APIs Used | Notes |
|---|---|---|---|
| [drivers/enc28j60/enc28j60.c](../../drivers/enc28j60/enc28j60.c) | `tcpip` / `enc_rx` / `EXTI4` ISR | `xTaskGetSchedulerState()`, `vTaskDelay()`, `vTaskNotifyGiveFromISR()`, `portYIELD_FROM_ISR()` | `EXTI4` ISR notifies `enc_rx` directly via `vTaskNotifyGiveFromISR()`—no SPI in ISR! |
| [drivers/w25q/w25q.c](../../drivers/w25q/w25q.c) | `storage` task | `xTaskGetSchedulerState()`, `vTaskDelay()`, `xTaskGetTickCount()` | Yields 1 tick while polling flash busy (`WIP`) bit instead of hogging CPU. |
| [middleware/lwip_port/ethernetif_enc28j60.c](../../middleware/lwip_port/ethernetif_enc28j60.c) | `enc_rx` (`prio 5`) | `xTaskCreateStatic()`, `xTaskGetCurrentTaskHandle()`, `ulTaskNotifyTake()` | Passes own handle to `enc28j60_start()`, then sleeps on `ulTaskNotifyTake(pdTRUE, 50 ms)`. |
| [third_party/lwip/contrib/ports/freertos/sys_arch.c](../../third_party/lwip/contrib/ports/freertos/sys_arch.c) | `tcpip` (`prio 4`) + `netconn` | `xTaskCreate()` (**dynamic**), `vTaskDelay()`, `xTaskGetTickCount()`, `xTaskGetCurrentTaskHandle()`, `taskENTER_CRITICAL()`, `taskEXIT_CRITICAL()`, `vTaskSet/pvTaskGetThreadLocalStoragePointer()` | Also dynamically creates recursive mutexes (`sys_arch_protect`), binary semaphores, and mailboxes (`xQueueCreate`) from `heap_4`. |

### 3.5 Optional Demos (`make DEMO=...`)
| File | Task Name | `tasks.c` APIs Used | Other FreeRTOS APIs |
|---|---|---|---|
| [app/demos/tcp_echo.c](../../app/demos/tcp_echo.c) | `echo` (`DEMO=tcp_echo`) | `xTaskCreateStatic()`, `vTaskDelay()` | — *(lwIP `netconn`)* |
| [app/demos/plusio_demo.c](../../app/demos/plusio_demo.c) | `pio` (`DEMO=plusio`) | `xTaskCreateStatic()`, `xTaskGetTickCount()` | — |
| [app/mqtt/mqtt_demo.c](../../app/mqtt/mqtt_demo.c) | `mqtt` (`DEMO=mqtt`) | `xTaskCreateStatic()`, `xTaskGetTickCount()`, `vTaskDelay()` | — |
| [app/ota/ota_task.c](../../app/ota/ota_task.c) | `ota` (`DEMO=ota`) | `xTaskCreateStatic()`, `vTaskDelay()`, `taskENTER_CRITICAL()`, `taskEXIT_CRITICAL()`, `uxTaskGetStackHighWaterMark()` | `xQueueCreateStatic()`, `xQueueSend()`, `xQueueReceive()` |

---

## 4. Key Teaching Takeaways to Highlight

1. **Every user task uses `xTaskCreateStatic` (`tasks.c`):** Only lwIP's `sys_arch.c` calls dynamic `xTaskCreate()` (which is why `heap_4` exists).
2. **Task Notifications vs. Binary Semaphores:** `sensor_task` and `enc_rx` use direct-to-task notifications (`xTaskNotifyGive` / `vTaskNotifyGiveFromISR` / `ulTaskNotifyTake`), saving ~80 bytes of static semaphore RAM and running faster than a semaphore. By contrast, `io_mode_circ_buf.c` uses a binary semaphore (`StaticSemaphore_t`) because different tasks could potentially read from an IO handle across its lifetime.
3. **Why `uxTaskGetStackHighWaterMark(NULL)` appears in `ota_task.c`:** Demonstrates how trainees can measure real worst-case stack consumption before shrinking stack sizes in `docs/memory-budget.md`.
