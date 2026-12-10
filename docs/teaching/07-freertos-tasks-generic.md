# 07 — FreeRTOS `tasks.c`: Internals & Categorized API Guide (Kernel V11.1.0)

> **Version Notice:** FreeRTOS is an actively evolving codebase. Everything in this guide is verified against **FreeRTOS-Kernel `V11.1.0`** (`tskKERNEL_VERSION_NUMBER = "V11.1.0"`, `Major = 11`, `Minor = 1`, `Build = 0`), vendored unmodified at [third_party/freertos/tasks.c](../../third_party/freertos/tasks.c) and [third_party/freertos/include/task.h](../../third_party/freertos/include/task.h).
>
> Newer or older FreeRTOS versions differ in notable ways—for example:
> - **V10.4.0+:** Single task notification replaced with an **array** (`*Indexed` APIs, `configTASK_NOTIFICATION_ARRAY_ENTRIES`).
> - **V11.0.0+:** Official **SMP multi-core** support (`configNUMBER_OF_CORES`, `*AffinitySet`, `vTaskCoreAffinitySet`, `vTaskPreemptionDisable`), `configKERNEL_PROVIDED_STATIC_MEMORY` for idle/timer tasks, and bounded-buffer diagnostic functions (`vTaskListTasks`, `vTaskGetRunTimeStatistics`).

---

## Part A — Understanding `tasks.c` in Small, Organized Bits

`tasks.c` (~8,700 lines) is the **heart of the scheduler**. Together with `list.c` (doubly-linked sorted/unsorted lists) and `queue.c` (queues, semaphores, mutexes), it implements multitasking. You can understand `tasks.c` in **5 small building blocks**:

### Bit 1: What a "Task" Really Is — The TCB (`tskTCB` / `TCB_t`)
Every task is represented in RAM by one **Task Control Block** ([tasks.c L358–L436](../../third_party/freertos/tasks.c#L358-L436)). Its key fields:

| TCB Field | Why It Exists |
|---|---|
| `volatile StackType_t *pxTopOfStack` | **Must be field #0.** Assembly context-switch code (`PendSV_Handler`) saves/restores CPU registers right at `*pxTopOfStack`. |
| `ListItem_t xStateListItem` | Connects this task to **one state list** at a time: Ready, Delayed (Blocked), Suspended, or Waiting Termination. |
| `ListItem_t xEventListItem` | Connects a Blocked task to an **event list** (e.g., waiting on a queue/semaphore) sorted by reverse priority (`configMAX_PRIORITIES - uxPriority`). |
| `UBaseType_t uxPriority` | Current priority (`0` = idle/lowest). May temporarily rise via priority inheritance (`uxBasePriority` remembers original priority). |
| `StackType_t *pxStack` / `pxEndOfStack` | Stack bounds (filled with `0xa5` at creation for overflow and high-water-mark checks). |
| `char pcTaskName[...]` | Human-readable debug name. |
| `ulNotifiedValue[]` / `ucNotifyState[]` | Embedded direct-to-task notification slots (no separate queue/semaphore object needed). |
| `uint8_t ucStaticallyAllocated` | Records whether TCB and/or stack were static (`xTaskCreateStatic`) so `vTaskDelete()` never frees static buffers. |

### Bit 2: Task State Machine & The Kernel Lists
At any moment, `pxCurrentTCB` points to the **Running** task. Every other task sits in one of these static `List_t` structures inside `tasks.c` ([L459–L477](../../third_party/freertos/tasks.c#L459-L477)):

```mermaid
stateDiagram-v2
    [*] --> Ready : "xTaskCreate / xTaskCreateStatic"
    Ready --> Running : "vTaskSwitchContext()"
    Running --> Ready : "Tick / taskYIELD() / Preemption"
    Running --> Blocked : "vTaskDelay() / Queue / Semaphore / NotifyTake\n(moves to pxDelayedTaskList + optional EventList)"
    Blocked --> Ready : "Timeout expires OR Event / Notify arrives\n(or xTaskResume / xTaskAbortDelay)"
    Ready --> Suspended : "vTaskSuspend()"
    Running --> Suspended : "vTaskSuspend()"
    Blocked --> Suspended : "vTaskSuspend()"
    Suspended --> Ready : "vTaskResume() / xTaskResumeFromISR()"
    Running --> Deleted : "vTaskDelete()\n(xTasksWaitingTermination -> freed by Idle Task)"
```

- **`pxReadyTasksLists[configMAX_PRIORITIES]`:** One FIFO list per priority level. Tasks of the same priority rotate via `listGET_OWNER_OF_NEXT_ENTRY()`.
- **`xDelayedTaskList1` & `xDelayedTaskList2` (pointed to by `pxDelayedTaskList` & `pxOverflowDelayedTaskList`):** Sorted by wake-up tick! Using **two lists** cleanly handles 32-bit `xTickCount` wrap-around: wake times that overflow go into `pxOverflowDelayedTaskList`, and when `xTickCount` wraps to `0`, `taskSWITCH_DELAYED_LISTS()` swaps the two pointers in $O(1)$ time.
- **`xPendingReadyList`:** If an ISR unblocks a task while the scheduler is suspended (`vTaskSuspendAll()`), the task waits here until `xTaskResumeAll()` moves it into `pxReadyTasksLists`.
- **`xSuspendedTaskList`:** Holds tasks stopped indefinitely via `vTaskSuspend()` (or blocked with `portMAX_DELAY` when `INCLUDE_vTaskSuspend == 1`).
- **`xTasksWaitingTermination`:** When a task calls `vTaskDelete(NULL)` on itself, it cannot free its own running stack—so it lands here and the **Idle task (`prvIdleTask`)** cleans it up (`prvCheckTasksWaitingTermination()`).

### Bit 3: How the Scheduler Picks the Next Task (`vTaskSwitchContext`)
`tasks.c` supports two selection strategies ([L159–L242](../../third_party/freertos/tasks.c#L159-L242)):
1. **Generic C (`configUSE_PORT_OPTIMISED_TASK_SELECTION == 0`):** Scans downward from `uxTopReadyPriority` checking `listLIST_IS_EMPTY()`.
2. **Port-Optimized (`== 1`, used on STM32 Cortex-M4F):** Uses a single 32-bit bitmap (`uxTopReadyPriority`) where bit `p` is `1` if `pxReadyTasksLists[p]` is non-empty. ARM's single-cycle `CLZ` (Count Leading Zeros) instruction finds the highest priority in **$O(1)$ constant time**, then `listGET_OWNER_OF_NEXT_ENTRY()` advances the round-robin cursor for that priority.

### Bit 4: How a Tick & Context Switch Happen
1. `SysTick_Handler` (`xPortSysTickHandler`) increments `xTickCount` inside **`xTaskIncrementTick()`**.
2. `xTaskIncrementTick()` checks `xNextTaskUnblockTime`: if `xTickCount >= xNextTaskUnblockTime`, it wakes all expired tasks from `pxDelayedTaskList` into `pxReadyTasksLists`. If a woken task has higher priority than `pxCurrentTCB` (or another task shares the current priority with `configUSE_TIME_SLICING == 1`), it returns `pdTRUE`.
3. The port pends **PendSV** (lowest interrupt priority). When interrupts finish, `PendSV_Handler` saves the old task's registers onto its stack, calls **`vTaskSwitchContext()`** to update `pxCurrentTCB`, and restores the new task's registers.

### Bit 5: How `tasks.c` Bridges to `queue.c` (Semaphores, Mutexes, Queues)
`queue.c` never touches `pxReadyTasksLists` directly. Instead, `tasks.c` exposes internal bridge helpers (`vTaskPlaceOnEventList`, `xTaskRemoveFromEventList`, `xTaskPriorityInherit`, `xTaskPriorityDisinherit`, `vTaskSetTimeOutState`, `xTaskCheckForTimeOut`) so queues/mutexes can block, wake, and inherit priorities safely.

---

## Part B — Complete Categorized Catalog of `tasks.c` / `task.h` APIs (V11.1.0)

### 1. Task Creation
| API | Allocation | Guard / Config | Notes |
|---|---|---|---|
| `xTaskCreate(...)` | Dynamic (`pvPortMalloc`) | `configSUPPORT_DYNAMIC_ALLOCATION == 1` | Returns `pdPASS` / `errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY`. |
| `xTaskCreateStatic(...)` | Static (caller provides stack + `StaticTask_t`) | `configSUPPORT_STATIC_ALLOCATION == 1` | Returns `TaskHandle_t` (`NULL` if buffers are `NULL`). **Zero heap.** |
| `xTaskCreateRestricted(...)` | Dynamic + MPU regions | `portUSING_MPU_WRAPPERS == 1` & dynamic | Creates an MPU-protected task via `TaskParameters_t`. |
| `xTaskCreateRestrictedStatic(...)` | Static + MPU regions | `portUSING_MPU_WRAPPERS == 1` & static | Static variant of MPU-protected task. |
| `xTaskCreateAffinitySet(...)` | Dynamic + core mask | `configNUMBER_OF_CORES > 1` & `configUSE_CORE_AFFINITY == 1` | Pins task to allowed CPU cores (SMP). |
| `xTaskCreateStaticAffinitySet(...)` | Static + core mask | `configNUMBER_OF_CORES > 1` & `configUSE_CORE_AFFINITY == 1` | Static SMP affinity task creation. |
| `xTaskCreateRestrictedAffinitySet(...)` | Dynamic + MPU + core mask | SMP + MPU + dynamic | SMP MPU variant. |
| `xTaskCreateRestrictedStaticAffinitySet(...)` | Static + MPU + core mask | SMP + MPU + static | Static SMP MPU variant. |
| `vTaskAllocateMPURegions(...)` | — | `portUSING_MPU_WRAPPERS == 1` | Dynamically updates MPU regions for a task. |

### 2. Task Deletion
| API | Guard / Config | Notes |
|---|---|---|
| `vTaskDelete(xTaskToDelete)` | `INCLUDE_vTaskDelete == 1` | Pass `NULL` to delete self. Dynamic memory is freed by Idle task; static tasks must be freed (if ever reused) only after Idle cleans up. |

### 3. Delay & Timeout Control
| API | Guard / Config | Notes |
|---|---|---|
| `vTaskDelay(xTicksToDelay)` | `INCLUDE_vTaskDelay == 1` | **Relative delay** from *now*. `0` yields to equal/higher ready tasks. |
| `xTaskDelayUntil(pxPreviousWakeTime, xTimeIncrement)` | `INCLUDE_xTaskDelayUntil == 1` | **Periodic fixed-frequency delay** (prevents drift). Returns `pdTRUE` if task actually delayed, `pdFALSE` if deadline already passed. |
| `vTaskDelayUntil(...)` | `INCLUDE_xTaskDelayUntil == 1` | Legacy macro wrapping `xTaskDelayUntil` (void return). |
| `xTaskAbortDelay(xTask)` | `INCLUDE_xTaskAbortDelay == 1` | Forces a Blocked task out of its delay/wait immediately into Ready. |
| `vTaskSetTimeOutState(pxTimeOut)` | Always available | Captures `{xOverflowCount, xTimeOnEntering}` for multi-step blocking loops. |
| `xTaskCheckForTimeOut(pxTimeOut, pxTicksToWait)` | Always available | Computes remaining ticks across tick wraps; returns `pdTRUE` when total elapsed $\ge$ timeout. |

### 4. Task Suspend & Resume
| API | Context | Guard / Config | Notes |
|---|---|---|---|
| `vTaskSuspend(xTaskToSuspend)` | Task | `INCLUDE_vTaskSuspend == 1` | Moves task (`NULL` = self) unconditionally to `xSuspendedTaskList`. Calls do not stack—one `vTaskResume()` wakes it. |
| `vTaskResume(xTaskToResume)` | Task | `INCLUDE_vTaskSuspend == 1` | Moves a suspended task back to Ready. |
| `xTaskResumeFromISR(xTaskToResume)` | ISR | `INCLUDE_vTaskSuspend == 1` & `INCLUDE_xTaskResumeFromISR == 1` | ISR-safe resume; returns `pdTRUE` if a yield is needed (`portYIELD_FROM_ISR`). |

### 5. Priority, Preemption & Core Affinity Manipulation
| API | Context | Guard / Config | Notes |
|---|---|---|---|
| `uxTaskPriorityGet(xTask)` | Task | `INCLUDE_uxTaskPriorityGet == 1` | Reads current effective priority (may include inherited priority). |
| `uxTaskPriorityGetFromISR(xTask)` | ISR | `INCLUDE_uxTaskPriorityGet == 1` | ISR-safe priority query. |
| `uxTaskBasePriorityGet(xTask)` | Task | `INCLUDE_uxTaskPriorityGet == 1` & `configUSE_MUTEXES == 1` | Reads base priority (ignoring temporary mutex inheritance). |
| `uxTaskBasePriorityGetFromISR(xTask)` | ISR | `INCLUDE_uxTaskPriorityGet == 1` & `configUSE_MUTEXES == 1` | ISR-safe base priority query. |
| `vTaskPrioritySet(xTask, uxNewPriority)` | Task | `INCLUDE_vTaskPrioritySet == 1` | Changes base/current priority; yields immediately if a higher-priority task becomes eligible. |
| `vTaskCoreAffinitySet(xTask, uxMask)` | Task | SMP (`configNUMBER_OF_CORES > 1`, `configUSE_CORE_AFFINITY == 1`) | Sets allowed core bitmask. |
| `vTaskCoreAffinityGet(xTask)` | Task | SMP + `configUSE_CORE_AFFINITY == 1` | Reads allowed core bitmask. |
| `vTaskPreemptionDisable(xTask)` | Task | `configUSE_TASK_PREEMPTION_DISABLE == 1` | Prevents task from being preempted while running. |
| `vTaskPreemptionEnable(xTask)` | Task | `configUSE_TASK_PREEMPTION_DISABLE == 1` | Re-enables preemption for task. |

### 6. Scheduler Lifecycle, Suspension & Yielding
| API | Notes |
|---|---|
| `vTaskStartScheduler()` | Creates Idle task(s) (and Timer task if `configUSE_TIMERS == 1`), enables interrupts, starts first task. Never returns unless heap fails. |
| `vTaskEndScheduler()` | Stops tick/scheduler on ports that support returning to host OS (e.g., x86/POSIX simulator; no-op loop on Cortex-M). |
| `vTaskSuspendAll()` | Increments `uxSchedulerSuspended`: **stops context switches** while leaving interrupts enabled. Nestable! |
| `xTaskResumeAll()` | Decrements `uxSchedulerSuspended`; flushes `xPendingReadyList` and missed ticks; returns `pdTRUE` if a yield occurred. |
| `xTaskGetSchedulerState()` | Requires `INCLUDE_xTaskGetSchedulerState == 1` (or timers). Returns `taskSCHEDULER_NOT_STARTED`, `taskSCHEDULER_RUNNING`, or `taskSCHEDULER_SUSPENDED`. |
| `vTaskResetState()` | Resets `tasks.c` static globals before restarting a scheduler (simulator/test use). |
| `taskYIELD()` | Macro (`portYIELD()`) requesting immediate yield to another ready task of equal/higher priority. |

### 7. Critical Sections & Interrupt Control (`task.h` + `portmacro.h`)
| Macro / Function | Context | Notes |
|---|---|---|
| `taskENTER_CRITICAL()` / `taskEXIT_CRITICAL()` | Task | Nestable; raises `BASEPRI` to `configMAX_SYSCALL_INTERRUPT_PRIORITY` (cannot call blocking RTOS APIs inside!). |
| `taskENTER_CRITICAL_FROM_ISR()` / `taskEXIT_CRITICAL_FROM_ISR(saved)` | ISR | Nestable ISR-safe critical section (returns/restores `BASEPRI`). |
| `taskDISABLE_INTERRUPTS()` / `taskENABLE_INTERRUPTS()` | Any | Raw interrupt mask (non-nestable). Used in panic/assert halts. |
| `vTaskEnterCritical()` / `vTaskExitCritical()` / `*FromISR` | Kernel/SMP | Underlying functions used when `portCRITICAL_NESTING_IN_TCB == 1` or `configNUMBER_OF_CORES > 1`. |

### 8. Direct-to-Task Notifications (`configUSE_TASK_NOTIFICATIONS == 1`)
Every `*Indexed` API operates on slot `uxIndexToNotify`; the classic un-indexed macro targets index `0` (`tskDEFAULT_INDEX_TO_NOTIFY`).

| API | Context | Purpose |
|---|---|---|
| `xTaskNotify` / `xTaskNotifyIndexed` | Task | Sends event/32-bit value with action (`eNoAction`, `eSetBits`, `eIncrement`, `eSetValueWithOverwrite`, `eSetValueWithoutOverwrite`). |
| `xTaskNotifyAndQuery` / `xTaskNotifyAndQueryIndexed` | Task | Same, plus returns target task's previous notification value. |
| `xTaskNotifyFromISR` / `xTaskNotifyIndexedFromISR` | ISR | ISR-safe notification with `*pxHigherPriorityTaskWoken`. |
| `xTaskNotifyAndQueryFromISR` / `xTaskNotifyAndQueryIndexedFromISR` | ISR | ISR-safe notify + query previous value. |
| `xTaskNotifyGive` / `xTaskNotifyGiveIndexed` | Task | Fast lightweight counting/binary semaphore signal (`eIncrement`). |
| `vTaskNotifyGiveFromISR` / `vTaskNotifyGiveIndexedFromISR` | ISR | ISR-safe lightweight signal (`eIncrement`). |
| `xTaskNotifyWait` / `xTaskNotifyWaitIndexed` | Task | Waits for notification, clearing bits on entry/exit and reading value. |
| `ulTaskNotifyTake` / `ulTaskNotifyTakeIndexed` | Task | Waits for notification count > 0, then clears (`pdTRUE`, binary) or decrements (`pdFALSE`, counting). |
| `xTaskNotifyStateClear` / `xTaskNotifyStateClearIndexed` | Task | Clears pending notification state without changing value. |
| `ulTaskNotifyValueClear` / `ulTaskNotifyValueClearIndexed` | Task | Clears specific bits in notification value. |

### 9. Tick Count & Low-Power Tickless Helpers
| API | Guard / Config | Notes |
|---|---|---|
| `xTaskGetTickCount()` | Always available | Current kernel tick count (task context). |
| `xTaskGetTickCountFromISR()` | Always available | Current tick count (ISR context). |
| `xTaskCatchUpTicks(xTicksToCatchUp)` | Always available | Advances ticks missed during long interrupt-disabled windows, unblocking expired tasks. |
| `vTaskStepTick(xTicksToJump)` | `configUSE_TICKLESS_IDLE != 0` | Fast-forwards tick count after tickless sleep. |
| `eTaskConfirmSleepModeStatus()` | `configUSE_TICKLESS_IDLE != 0` | Checks inside `portSUPPRESS_TICKS_AND_SLEEP()` if CPU may enter sleep (`eAbortSleep`, `eStandardSleep`, `eNoTasksWaitingTimeout`). |

### 10. Task Inspection, Stack & Runtime Diagnostics
| API | Guard / Config | Notes |
|---|---|---|
| `xTaskGetCurrentTaskHandle()` / `*ForCore(id)` | `INCLUDE_xTaskGetCurrentTaskHandle == 1` (or mutexes/SMP) | Handle of currently running task. |
| `xTaskGetIdleTaskHandle()` / `*ForCore(id)` | `INCLUDE_xTaskGetIdleTaskHandle == 1` | Handle of Idle task. |
| `uxTaskGetNumberOfTasks()` | Always available | Total active tasks (including Idle/Timer). |
| `pcTaskGetName(xTask)` | Always available | Returns `pcTaskName` (`NULL` = current task). |
| `xTaskGetHandle(pcName)` | `INCLUDE_xTaskGetHandle == 1` | Linear search across all lists by name (slow—do not call frequently). |
| `xTaskGetStaticBuffers(xTask, ...)` | `configSUPPORT_STATIC_ALLOCATION == 1` | Retrieves stack and TCB pointers of a static task. |
| `eTaskGetState(xTask)` | `INCLUDE_eTaskGetState == 1` | Returns `eRunning`, `eReady`, `eBlocked`, `eSuspended`, `eDeleted`, `eInvalid`. |
| `vTaskGetInfo(xTask, pxTaskStatus, ...)` | `configUSE_TRACE_FACILITY == 1` | Fills `TaskStatus_t` (state, priority, high-water mark, runtime). |
| `uxTaskGetSystemState(pxArray, uxSize, pulTotal)` | `configUSE_TRACE_FACILITY == 1` | Snapshot of every task's `TaskStatus_t` (suspends scheduler while scanning!). |
| `uxTaskGetStackHighWaterMark(xTask)` / `*2(xTask)` | `INCLUDE_uxTaskGetStackHighWaterMark == 1` / `*2 == 1` | Minimum remaining stack space ever seen (in **words**; `*2` returns `configSTACK_DEPTH_TYPE`). |
| `vTaskListTasks(buf, len)` / `vTaskList(buf)` | `configUSE_TRACE_FACILITY == 1` & `configUSE_STATS_FORMATTING_FUNCTIONS > 0` | Human-readable task table (`X`/`B`/`R`/`D`/`S`). `vTaskListTasks` adds buffer length safety. |
| `vTaskGetRunTimeStatistics(buf, len)` / `vTaskGetRunTimeStats(buf)` | `configGENERATE_RUN_TIME_STATS == 1` & stats formatting > 0 | CPU % table per task. |
| `ulTaskGetRunTimeCounter(xTask)` / `*Percent(xTask)` / `ulTaskGetIdleRunTime*()` | `configGENERATE_RUN_TIME_STATS == 1` | Raw counter & percentage queries. |
| `uxTaskGetTaskNumber(xTask)` / `vTaskSetTaskNumber(xTask, n)` | `configUSE_TRACE_FACILITY == 1` | Third-party trace ID field on TCB. |

### 11. Application Hooks, Tags & Thread-Local Storage (TLS)
| API / Callback | Guard / Config | Notes |
|---|---|---|
| `vTaskSetApplicationTaskTag` / `xTaskGetApplicationTaskTag*` | `configUSE_APPLICATION_TASK_TAG == 1` | Attaches a function/tag pointer to a task. |
| `xTaskCallApplicationTaskHook(xTask, arg)` | `configUSE_APPLICATION_TASK_TAG == 1` | Invokes a task's registered tag hook. |
| `vTaskSetThreadLocalStoragePointer` / `pvTaskGetThreadLocalStoragePointer` | `configNUM_THREAD_LOCAL_STORAGE_POINTERS > 0` | Per-task `void *` slots (e.g., lwIP uses slot 0 when `LWIP_NETCONN_SEM_PER_THREAD == 1`). |
| `vApplicationIdleHook()` | `configUSE_IDLE_HOOK == 1` | User callback called each Idle task iteration (must never block!). |
| `vApplicationTickHook()` | `configUSE_TICK_HOOK == 1` | User callback called from `xTaskIncrementTick()` (ISR context!). |
| `vApplicationStackOverflowHook(xTask, pcName)` | `configCHECK_FOR_STACK_OVERFLOW > 0` | Triggered on stack overflow (`1` = SP check, `2` = last 16 bytes `0xa5` check). |
| `vApplicationMallocFailedHook()` | `configUSE_MALLOC_FAILED_HOOK == 1` | Triggered when `pvPortMalloc()` returns `NULL`. |
| `vApplicationGetIdleTaskMemory(...)` / `vApplicationGetPassiveIdleTaskMemory(...)` / `vApplicationGetTimerTaskMemory(...)` | `configSUPPORT_STATIC_ALLOCATION == 1` & `configKERNEL_PROVIDED_STATIC_MEMORY == 0` | User-supplied static TCB/stack for kernel tasks (in V11.1.0, `tasks.c` provides defaults when `configKERNEL_PROVIDED_STATIC_MEMORY == 1`). |

### 12. Internal Kernel, Port & `queue.c` Bridge Functions (Do Not Call Directly from App Code)
Exposed in `task.h` for `port.c`, `queue.c`, `event_groups.c`, and MPU wrappers:
- **Scheduler & Tick Port Hooks:** `xTaskIncrementTick()`, `vTaskSwitchContext()`, `vTaskMissedYield()`, `vTaskYieldWithinAPI()`.
- **Event List Blocking (`queue.c` / `stream_buffer.c`):** `vTaskPlaceOnEventList()`, `vTaskPlaceOnUnorderedEventList()`, `vTaskPlaceOnEventListRestricted()`, `xTaskRemoveFromEventList()`, `vTaskRemoveFromUnorderedEventList()`, `vTaskInternalSetTimeOutState()`, `uxTaskResetEventItemValue()`.
- **Mutex Priority Inheritance (`queue.c`):** `xTaskPriorityInherit()`, `xTaskPriorityDisinherit()`, `vTaskPriorityDisinheritAfterTimeout()`, `pvTaskIncrementMutexHeldCount()`.
- **MPU Access Control:** `xTaskGetMPUSettings()`, `vGrantAccessToKernelObject()`, `vRevokeAccessToKernelObject()`, `vPortGrantAccessToKernelObject()`, `vPortRevokeAccessToKernelObject()`.
