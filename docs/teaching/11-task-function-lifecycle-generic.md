# 11 — How a Task Function Runs (Creation, Wake-up, `for (;;)`)

> Generic RTOS lesson. It applies to any FreeRTOS task, in any project. No module from this repository is needed to follow it.

## Session Goal
Answer two questions that trip up most newcomers to RTOS firmware:

1. When a task "wakes up", does the scheduler call the task function again?
2. Does the code *above* the `for (;;)` run only once?

---

## 1. The Short Answers

| Question | Answer |
|---|---|
| Is the task function called again on every wake-up? | **No.** It is entered **once**. The task then lives inside it, normally inside a `for (;;)`. |
| Does a "wake-up" restart the function? | **No.** A wake-up is a blocking call (delay, queue receive, semaphore take, notification wait, ...) **returning**. Execution continues on the next instruction. |
| Does the code above `for (;;)` run only once? | **Yes.** It runs once, when the task first gets the CPU. |
| Does that happen inside the create call? | **No.** Creation only prepares the task. The code runs later, when the scheduler first picks it. |

---

## 2. Creation Is Not Execution

```c
static void my_task(void *arg);                 /* the task function */

void app_start(void)
{
    xTaskCreateStatic(my_task, "name", STACK_WORDS, NULL, PRIORITY, stack_buf, &tcb);
    /* my_task has NOT executed a single line yet */
}

int main(void)
{
    app_start();               /* create tasks: nothing runs yet */
    vTaskStartScheduler();     /* now tasks start getting the CPU */
}
```

`xTaskCreate` / `xTaskCreateStatic` does **not** call `my_task`. It:

1. Obtains a stack and a TCB (from the heap, or from the caller for the `Static` variant).
2. Builds a fake initial register frame on that stack, so the first context switch "returns into" `my_task`.
3. Puts the TCB on the Ready list.
4. Returns a handle.

The first line of `my_task` runs only after the scheduler is running **and** has picked this task by priority. That may be immediately, or much later if higher-priority tasks keep the CPU.

---

## 3. Anatomy of a Task Function

```c
static void my_task(void *arg)
{
    /* ---- ONE-TIME PREAMBLE: runs once per task lifetime ---- */
    init_resources();              /* open handles, create objects, set up state */
    wait_until_dependency_ready(); /* may loop many times, but is entered once   */

    /* ---- STEADY STATE: repeats for the life of the task ---- */
    for (;;) {
        wait_for_something();      /* BLOCKS: delay / queue / semaphore / notify */
        handle_it();
    }

    /* never reached: a task function must not return */
}
```

Rules that follow from this layout:

- **Everything above the `for (;;)` runs once.** A loop in the preamble (for example "retry until a dependency is ready") may iterate many times, but the preamble as a whole is never revisited.
- **Resources created in the preamble live for the whole task.** This is why one-time initialisation belongs above the loop.
- **Locals declared before the loop persist** for the whole life of the task. **Locals declared inside the loop** are re-initialised on every iteration.
- **The function must never return.** Falling off the end of a FreeRTOS task function is an error. A task that wants to end calls `vTaskDelete(NULL)`.

---

## 4. What a "Wake-up" Really Is

Each task owns a private stack. Its program counter, local variables and call chain all live there (plus the saved CPU registers). When the task blocks, the scheduler saves that state. When the task becomes ready and is picked again, the state is restored and the task **resumes mid-function**.

```mermaid
sequenceDiagram
    participant T as Task
    participant S as Scheduler
    participant E as Event source (timer, ISR, other task)

    T->>S: blocking call (delay / queue receive / ...)
    Note over T: Not ready. Other tasks run.
    E-->>S: timeout expires OR event arrives
    S->>T: task is Ready, then picked by priority
    Note over T: Resumes INSIDE the blocking call,<br/>which now returns
    T->>T: handle the event
    T->>S: loops back, blocks again
```

The task is **never restarted from the top**. The only thing that "wakes" it is the blocking call returning, because either its timeout expired or the event it waited for arrived.

---

## 5. Why Every Loop Iteration Must Block

A task that never blocks spins forever. It **starves every lower-priority task** (and, with equal priorities, wastes its time slices).

| Blocking call | Wakes when |
|---|---|
| `vTaskDelay` / `vTaskDelayUntil` | the time elapses |
| `xQueueReceive` / `xQueueSend` | data or space is available, or the timeout expires |
| `xSemaphoreTake` | the semaphore is given, or the timeout expires |
| `ulTaskNotifyTake` / `xTaskNotifyWait` | another task or an ISR notifies it, or the timeout expires |
| Any library call that waits internally (sockets, file/flash I/O, ...) | the library's event happens |

Good practice: give the blocking call a **timeout** rather than waiting forever, so the loop still runs periodic housekeeping (watchdog check-in, health flags) even when no events arrive.

---

## 6. Common Mistakes

| Mistake | Result |
|---|---|
| Task function returns | Crash or assert. Use `vTaskDelete(NULL)` to end a task. |
| Loop with no blocking call | Busy-spin. Lower-priority tasks never run. |
| Initialisation placed inside the loop | Re-runs every iteration (leaks, duplicate objects, repeated side effects). |
| Assuming locals reset on wake-up | They don't. Variables outside the loop body keep their values. |
| Expecting `create` to run the function | Nothing runs until the scheduler picks the task. Code after `create` runs first. |
| Sharing state with a second instance of the same function | Each task has its own stack (locals are private), but `static` and global variables are shared. |

---

## 7. Summary Cheat Sheet

| Concept | Rule |
|---|---|
| Task function | Entry point, entered **once**, never returns |
| `xTaskCreate*` | Prepares stack + TCB, marks Ready, **does not run** the function |
| First run | When the scheduler first picks the task (after `vTaskStartScheduler()`) |
| Code above `for (;;)` | Runs **once** per task lifetime |
| Code inside `for (;;)` | Runs repeatedly, **resuming** after each blocking call |
| Wake-up | A blocking call returns. The function is **not** restarted |
| Stack variables | Persist across blocking calls; per-iteration locals are re-initialised each loop |
| Every loop needs | At least one blocking call |
| Ending a task | `vTaskDelete(NULL)`, never `return` |

---

## 8. Related Reading

- [07-freertos-tasks-generic.md](07-freertos-tasks-generic.md): TCB anatomy, state lists, tick/PendSV flow.
- [08-freertos-eco-connect-apis.md](08-freertos-eco-connect-apis.md): which kernel APIs each Eco-Connect task uses (see any task file under `app/` for a concrete instance of this pattern).
