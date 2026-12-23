# 14 — Deep Dive: How FreeRTOS Uses `Queue_t` as Semaphore & Mutex (Kernel V11.1.0)

> **Review status:** written by another tool; not yet reviewed line by line against the source. Check a claim in `queue.c` / `tasks.c` before quoting it.

> **Verified against FreeRTOS-Kernel V11.1.0:** [semphr.h](../../third_party/freertos/include/semphr.h), [queue.c](../../third_party/freertos/queue.c), and [tasks.c](../../third_party/freertos/tasks.c).

In FreeRTOS, **there is no separate `Semaphore_t` or `Mutex_t` structure**. In `semphr.h` (line 38):

```c
typedef QueueHandle_t SemaphoreHandle_t;
```

Every binary semaphore, counting semaphore, mutex, and recursive mutex is a **`Queue_t` (`xQUEUE`)** whose **`uxItemSize` is `0`**. The "queue" allocates **zero bytes of item storage**; instead, `uxMessagesWaiting` *becomes* the semaphore token count, and unused queue ring-buffer pointers are repurposed via a C `union` to track mutex ownership and priority inheritance.

---

## 1. The Core Data Trick: `Queue_t` and Its `union` (`queue.c` L65–L136)

Look closely at `struct QueueDefinition` (`Queue_t`) in [queue.c L103–L136](../../third_party/freertos/queue.c#L103-L136):

```c
#define uxQueueType               pcHead
#define queueQUEUE_IS_MUTEX       NULL

typedef struct QueuePointers {
    int8_t * pcTail;      /* end of ring buffer */
    int8_t * pcReadFrom;  /* last read slot in ring buffer */
} QueuePointers_t;

typedef struct SemaphoreData {
    TaskHandle_t xMutexHolder;        /* task currently holding the mutex */
    UBaseType_t  uxRecursiveCallCount; /* recursive take depth */
} SemaphoreData_t;

typedef struct QueueDefinition {
    int8_t * pcHead;      /* ring start for queues; NULL => MUTEX; pxNewQueue => semaphore */
    int8_t * pcWriteTo;

    union {
        QueuePointers_t xQueue;       /* used ONLY when uxItemSize > 0 */
        SemaphoreData_t xSemaphore;   /* used ONLY when uxQueueType == NULL (mutex) */
    } u;

    List_t xTasksWaitingToSend;       /* priority-ordered blocked givers/senders */
    List_t xTasksWaitingToReceive;    /* priority-ordered blocked takers/receivers */

    volatile UBaseType_t uxMessagesWaiting; /* queue item count OR semaphore token count */
    UBaseType_t uxLength;                   /* max items OR max semaphore count (1 for binary/mutex) */
    UBaseType_t uxItemSize;                 /* bytes per item; 0 for ALL semaphores/mutexes */
    volatile int8_t cRxLock;
    volatile int8_t cTxLock;
    ...
} Queue_t;
```

### The `pcHead` Sentinel Trick (`prvInitialiseNewQueue`, L576–L588)
- For a normal data queue (`uxItemSize > 0`), `pcHead` points to the ring buffer storage.
- For a **semaphore** (`uxItemSize == 0`), there is no storage buffer—**yet `pcHead` cannot be left `NULL`**, because `pcHead == NULL` (`uxQueueType == queueQUEUE_IS_MUTEX`) is the secret tag that tells `queue.c` **"this object is a mutex!"**
- So `prvInitialiseNewQueue()` sets `pxNewQueue->pcHead = (int8_t *)pxNewQueue` (a safe non-NULL address) for binary and counting semaphores, and `prvInitialiseMutex()` overwrites `pxNewQueue->uxQueueType = NULL` (`queueQUEUE_IS_MUTEX`) for mutexes.

---

## 2. How Each Type Maps onto `Queue_t`

| Type | Macro / Creator (`semphr.h` $\rightarrow$ `queue.c`) | `uxLength` | `uxItemSize` | `uxQueueType` (`pcHead`) | Initial `uxMessagesWaiting` | Priority Inheritance? | ISR Safe? |
|---|---|---|---|---|---|---|---|
| **Binary Semaphore** | `xSemaphoreCreateBinary[Static]` $\rightarrow$ `xQueueGenericCreate[Static]` | `1` | `0` | `pxNewQueue` (non-NULL) | **`0` (empty — must `Give` first)** | No | Yes |
| **Legacy Binary** *(deprecated)* | `vSemaphoreCreateBinary` | `1` | `0` | `pxNewQueue` | **`1`** (macro calls `xSemaphoreGive` immediately) | No | Yes |
| **Counting Semaphore** | `xSemaphoreCreateCounting[Static]` | `uxMaxCount` | `0` | `pxNewQueue` | `uxInitialCount` | No | Yes |
| **Mutex** | `xSemaphoreCreateMutex[Static]` $\rightarrow$ `xQueueCreateMutex[Static]` | `1` | `0` | **`NULL` (`queueQUEUE_IS_MUTEX`)** | **`1` (available — `prvInitialiseMutex` gives it)** | **Yes** | **No** |
| **Recursive Mutex** | `xSemaphoreCreateRecursiveMutex[Static]` | `1` | `0` | **`NULL` (`queueQUEUE_IS_MUTEX`)** | **`1` (`uxRecursiveCallCount = 0`)** | **Yes** | **No** |

*(Look at [io_mode_zero_copy.c L39–L41](../../app/io/io_mode_zero_copy.c#L39-L41) in Eco-Connect: when `io_zc_init` creates a binary semaphore with `xSemaphoreCreateBinaryStatic()`, it explicitly calls `xSemaphoreGive()` right away because modern `xSemaphoreCreateBinaryStatic()` starts at `0`, whereas `xSemaphoreCreateMutexStatic()` starts at `1` inside `prvInitialiseMutex()`!)*

---

## 3. Taking a Semaphore or Mutex: `xQueueSemaphoreTake()` (`queue.c` L1652–L1874)

`xSemaphoreTake(xSemaphore, xBlockTime)` expands directly to `xQueueSemaphoreTake()`. Why didn't FreeRTOS just reuse `xQueueReceive()`? Because **mutex priority inheritance and timeout disinheritance** require dedicated logic around blocking:

```mermaid
flowchart TD
    START["xQueueSemaphoreTake(pxQueue, xTicksToWait)"] --> FAST{"taskENTER_CRITICAL()<br/>uxMessagesWaiting > 0?"}
    FAST -- "Yes (available)" --> DEC["uxMessagesWaiting--"]
    DEC --> IS_M1{"uxQueueType ==<br/>queueQUEUE_IS_MUTEX?"}
    IS_M1 -- Yes --> HOLD["xMutexHolder = pvTaskIncrementMutexHeldCount()<br/>(pxCurrentTCB->uxMutexesHeld++)"]
    IS_M1 -- No --> UNBLK_TX
    HOLD --> UNBLK_TX["If xTasksWaitingToSend non-empty:<br/>unblock highest waiter (yield if higher prio)"]
    UNBLK_TX --> RET_OK["taskEXIT_CRITICAL() -> return pdPASS"]

    FAST -- "No (count == 0)" --> ZWAIT{"xTicksToWait == 0?"}
    ZWAIT -- Yes --> RET_EMPTY["return errQUEUE_EMPTY"]
    ZWAIT -- No --> LOCK["vTaskSuspendAll() + prvLockQueue(pxQueue)<br/>xTaskCheckForTimeOut()"]
    LOCK -- "Not timed out & still empty" --> IS_M2{"uxQueueType ==<br/>queueQUEUE_IS_MUTEX?"}
    IS_M2 -- Yes --> INH["xInheritanceOccurred =<br/>xTaskPriorityInherit(xMutexHolder)"]
    IS_M2 -- No --> BLOCK
    INH --> BLOCK["vTaskPlaceOnEventList(xTasksWaitingToReceive)<br/>prvUnlockQueue() + xTaskResumeAll() -> Yield"]
    BLOCK --> START

    LOCK -- "Timed out & still empty" --> CHK_INH{"xInheritanceOccurred<br/>== pdTRUE?"}
    CHK_INH -- Yes --> DIS_TO["uxHighest = prvGetDisinheritPriorityAfterTimeout(pxQueue)<br/>vTaskPriorityDisinheritAfterTimeout(xMutexHolder, uxHighest)"]
    CHK_INH -- No --> RET_TO["return errQUEUE_EMPTY"]
    DIS_TO --> RET_TO
```

### Why `vTaskSuspendAll()` + `prvLockQueue()` Around Blocking?
Inside the slow path (L1768–L1809), **two layers of protection** work together:
1. `vTaskSuspendAll()` stops task context switches, **while leaving interrupts enabled**.
2. `prvLockQueue()` sets `cRxLock = 0` and `cTxLock = 0` (`queueLOCKED_UNMODIFIED`).
   - If an ISR calls `xSemaphoreGiveFromISR()` while the task is busy placing itself onto `xTasksWaitingToReceive`, the ISR **does not touch the event list**; instead it increments `pxQueue->uxMessagesWaiting` and increments `cTxLock`!
   - Then `prvUnlockQueue()` (`queue.c` L2494) sees `cTxLock > 0` (meaning an ISR gave the semaphore mid-operation!) and moves the blocked task straight onto `xPendingReadyList`, which `xTaskResumeAll()` flushes to `pxReadyTasksLists` so the wakeup is **never lost**.

---

## 4. Giving a Semaphore or Mutex: `xQueueGenericSend()` & `prvCopyDataToQueue()`

`xSemaphoreGive(xSemaphore)` expands to:
```c
xQueueGenericSend(xSemaphore, NULL, 0U, queueSEND_TO_BACK);
```
Notice `xTicksToWait = 0`: you never block when giving a semaphore/mutex; if `uxMessagesWaiting == uxLength`, it immediately returns `errQUEUE_FULL`.

When there is room (`uxMessagesWaiting < uxLength`), `xQueueGenericSend()` calls **`prvCopyDataToQueue()`** ([queue.c L2390–L2470](../../third_party/freertos/queue.c#L2390-L2470)):
1. Checks `if (pxQueue->uxItemSize == 0)` — skips `memcpy` completely!
2. If `pxQueue->uxQueueType == queueQUEUE_IS_MUTEX`:
   - Calls **`xYieldRequired = xTaskPriorityDisinherit(pxQueue->u.xSemaphore.xMutexHolder)`**.
   - Clears **`pxQueue->u.xSemaphore.xMutexHolder = NULL`**.
3. Increments `pxQueue->uxMessagesWaiting++`.
4. Back in `xQueueGenericSend()`:
   - Checks `xTasksWaitingToReceive`: unblocks the highest-priority waiting task (`xTaskRemoveFromEventList()`). Because `xEventListItem` stores `configMAX_PRIORITIES - uxPriority`, the **head** of `xTasksWaitingToReceive` is always the highest-priority waiter!
   - If no task was waiting on this mutex *but* `xYieldRequired == pdTRUE` (multi-mutex out-of-order release corner case), yields anyway so higher-priority ready tasks can preempt the newly lowered task!

---

## 5. Deep Dive: Priority Inheritance & Disinheritance (`tasks.c` L6580–L6890)

### 5.1 Inheriting (`xTaskPriorityInherit`, `tasks.c` L6580)
Triggered when High-priority Task H tries to take a mutex currently held by Low-priority Task L (`pxMutexHolderTCB`):
1. If `pxMutexHolder == NULL` (mutex is unowned—e.g. `prvInitialiseMutex` edge or invalid state), does nothing.
2. If `pxMutexHolderTCB->uxPriority < pxCurrentTCB->uxPriority`:
   - Updates `pxMutexHolderTCB->xEventListItem` value to `configMAX_PRIORITIES - pxCurrentTCB->uxPriority` (unless `taskEVENT_LIST_ITEM_VALUE_IN_USE` is set by an event group).
   - If Task L is in a Ready list (`pxReadyTasksLists[oldPrio]`), removes it, clears the ready priority bitmap bit if that list became empty, updates `uxPriority = pxCurrentTCB->uxPriority`, and inserts it into `pxReadyTasksLists[newPrio]`.
   - If Task L is Blocked or Suspended, simply updates `uxPriority` in place.
   - Returns `pdTRUE` (`xInheritanceOccurred`).
3. **Subtlety (L6651–L6661):** What if Medium Task M already boosted L from `1` to `3`, and now High Task H (`prio 5`) boosts L, OR Task H (`prio 3`) arrives after someone else (`prio 5`) already boosted L? As long as `uxBasePriority < pxCurrentTCB->uxPriority`, `xTaskPriorityInherit` still returns `pdTRUE` so timeout tracking stays accurate!

### 5.2 Normal Disinheritance (`xTaskPriorityDisinherit`, `tasks.c` L6683)
Called inside `prvCopyDataToQueue()` when the holder calls `xSemaphoreGive()`:
1. Asserts **`pxTCB == pxCurrentTCB`** (a mutex MUST be given back by the running task that owns it!) and `pxTCB->uxMutexesHeld > 0`.
2. Decrements `pxTCB->uxMutexesHeld--`.
3. **Only if `pxTCB->uxMutexesHeld == 0`** and `uxPriority != uxBasePriority`:
   - Removes Task L from `pxReadyTasksLists[inheritedPrio]`.
   - Restores `pxTCB->uxPriority = pxTCB->uxBasePriority`.
   - Resets `xEventListItem` value and re-inserts into `pxReadyTasksLists[uxBasePriority]`.
   - Returns `pdTRUE` (`xYieldRequired`).
   - *(Why wait until `uxMutexesHeld == 0`? FreeRTOS uses a simplified single-`uxBasePriority` model—if a task holds multiple mutexes simultaneously, it holds its boosted priority until its **last** mutex is released.)*

### 5.3 Timeout Disinheritance (`vTaskPriorityDisinheritAfterTimeout`, `tasks.c` L6777)
Consider this tricky scenario:
- Low (`prio 1`) holds Mutex M.
- High (`prio 5`) blocks on M with `10 ms` timeout $\rightarrow$ Low inherits `prio 5`.
- Medium (`prio 3`) also blocks on M.
- **High times out after 10 ms** without getting M!

Low **cannot** drop all the way down to `prio 1`, because Medium (`prio 3`) is still waiting on M! Here is what `xQueueSemaphoreTake()` (L1836–L1859) does:
1. Calls **`prvGetDisinheritPriorityAfterTimeout(pxQueue)`** (`queue.c` L2365): reads the head item of `pxQueue->xTasksWaitingToReceive` (which is sorted by `configMAX_PRIORITIES - prio`) to recover the highest remaining waiter's priority (`3`, or `tskIDLE_PRIORITY` if nobody else is waiting).
2. Calls **`vTaskPriorityDisinheritAfterTimeout(xMutexHolder, uxHighestWaitingPriority)`**:
   - Sets `uxPriorityToUse = max(pxTCB->uxBasePriority, uxHighestWaitingPriority)` (here `max(1, 3) = 3`).
   - If `pxTCB->uxMutexesHeld == 1` and `pxTCB->uxPriority != uxPriorityToUse`, updates `pxTCB->uxPriority` (moving it between Ready lists if currently Ready, or leaving it in its Blocked/Suspended list if not).

---

## 6. Recursive Mutexes: Wrapper Layer (`queue.c` L756–L855)

A standard mutex deadlocks if the owning task tries to take it a second time. A recursive mutex adds a lightweight ownership check around `xQueueSemaphoreTake` / `xQueueGenericSend`:

- **`xQueueTakeMutexRecursive(xMutex, xTicksToWait)` (L815):**
  1. Checks `if (pxMutex->u.xSemaphore.xMutexHolder == xTaskGetCurrentTaskHandle())`:
     - Increments `uxRecursiveCallCount++` and **returns `pdPASS` immediately** without touching `uxMessagesWaiting` or blocking!
  2. Otherwise calls `xQueueSemaphoreTake(pxMutex, xTicksToWait)`. If obtained (`!= pdFAIL`), sets `uxRecursiveCallCount++` (`0 -> 1`).
- **`xQueueGiveMutexRecursive(xMutex)` (L756):**
  1. If `xMutexHolder != xTaskGetCurrentTaskHandle()`, returns **`pdFAIL`** immediately.
  2. Decrements `uxRecursiveCallCount--`.
  3. **Only when `uxRecursiveCallCount == 0`** does it call `xQueueGenericSend(pxMutex, NULL, 0, queueSEND_TO_BACK)` to actually release the mutex and disinherit priority.

---

## 7. Why Mutexes Are Illegal in ISRs — And How Eco-Connect Applies This

Look at `xQueueGiveFromISR()` (`queue.c` line 1353):
```c
configASSERT( !( ( pxQueue->uxQueueType == queueQUEUE_IS_MUTEX ) && ( pxQueue->u.xSemaphore.xMutexHolder != NULL ) ) );
```
An ISR is **not a task**—it has no `TCB_t`, no priority in `pxReadyTasksLists`, and cannot "own" a lock or inherit/disinherit priority.

### Real Example in Eco-Connect: [app/io/io_mode_zero_copy.c](../../app/io/io_mode_zero_copy.c)
Our IO layer explicitly distinguishes the two cases in `io_zc_init(&p->zc, bool isr_release)`:
1. **`/SPI2/` and `/I2C1/` (`isr_release = false`):** Uses **`xSemaphoreCreateMutexStatic()`**.
   - Tasks (`storage` at prio 1, `enc_rx` at prio 5, `tcpip` at prio 4) take and release the `/SPI2/` bus lock in task context, gaining **priority inheritance** automatically so `storage` never stalls `enc_rx` behind a mid-priority task (`http`/`proto`/`app`).
2. **UART zero-copy TX (`isr_release = true`):** Uses **`xSemaphoreCreateBinaryStatic()`** + an immediate `xSemaphoreGive()`.
   - Because `USART_IRQHandler` releases the lock after the final byte via `xSemaphoreGiveFromISR()`, a FreeRTOS mutex cannot be used here—it *must* be a binary semaphore.
