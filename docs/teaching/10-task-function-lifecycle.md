# 10 — Walkthrough: How a Task Function Runs (Creation, Wake-up, `for (;;)`)

## Session Goal
Answer two questions that trip up most newcomers to RTOS firmware:

1. When a task "wakes up", does the scheduler call the task function again?
2. Does the code *above* the `for (;;)` run only once?

Worked example throughout: `echo_task` in [tcp_echo.c](../../app/demos/tcp_echo.c) (`DEMO=tcp_echo`).

---

## 1. The Short Answers

| Question | Answer |
|---|---|
| Is the task function called again on every wake-up? | **No.** It is entered **once**. The task then lives inside it, normally inside a `for (;;)`. |
| Does a "wake-up" restart the function? | **No.** A wake-up is a blocking call (`vTaskDelay`, `netconn_accept`, a queue receive, ...) **returning**. Execution continues on the next instruction. |
| Does the code above `for (;;)` run only once? | **Yes.** It runs once, when the task first gets the CPU. |
| Does that happen inside `xTaskCreateStatic`? | **No.** Creation only prepares the task. The code runs later, when the scheduler first picks it. |

---

## 2. Creation Is Not Execution

`demo_start()` ([tcp_echo.c:124-130](../../app/demos/tcp_echo.c#L124-L130)) is an ordinary function, called once from `main()`:

```c
void demo_start(void)
{
    sup_id = sup_register("echo", 8000U);
    TaskHandle_t h = xTaskCreateStatic(echo_task, "echo", DEMO_TASK_STACK_WORDS, NULL,
                                       tskIDLE_PRIORITY + DEMO_TASK_PRIORITY, task_stack, &task_tcb);
    configASSERT(h != NULL);
}
```

`xTaskCreateStatic` does **not** call `echo_task`. It:

1. Uses the caller-supplied `task_tcb` and `task_stack` (both `static`, no heap).
2. Builds a fake initial register frame on that stack so the first context switch "returns into" `echo_task`.
3. Puts the TCB on the Ready list.
4. Returns the handle.

`echo_task` has not executed a single line yet. In [main.c:66-68](../../app/main.c#L66-L68) the order is:

```c
demo_start();                 /* create tasks: nothing runs yet */
...
vTaskStartScheduler();        /* now tasks start getting the CPU */
```

So the first line of `echo_task` runs only after the scheduler starts **and** picks this task by priority.

---

## 3. Anatomy of a Task Function

Layout of `echo_task` ([tcp_echo.c:89-122](../../app/demos/tcp_echo.c#L89-L122)):

```text
static void echo_task(void *arg)
{
    ┌─ ONE-TIME PREAMBLE  (lines 91-107) ─────────────────────────────┐
    │  (void)arg;                                                     │
    │  while (!net_stack_ready()) { checkin; vTaskDelay(100 ms); }    │
    │  listener = netconn_new / bind / listen   (error -> park loop)  │
    │  netconn_set_recvtimeout(listener, ECHO_POLL_MS);               │
    │  LOG_I("echo: listening ...");                                  │
    └─────────────────────────────────────────────────────────────────┘

    for (;;) {                                  ┐
        netconn_accept(listener, &c);   <- blocks │  STEADY STATE
        sup_checkin(sup_id);                      │  (lines 109-121)
        ... serve(c); close; delete ...           │  repeats for the
    }                                           ┘  life of the task
}
```

Rules that follow from this layout:

- **Everything above the `for (;;)` runs once.** The `while (!net_stack_ready())` loop may iterate many times, but the preamble as a whole is entered once and never revisited.
- **`listener` is created once** and reused for every client. This is why one-time initialisation belongs above the loop.
- **Locals declared before the loop persist** for the whole life of the task. **Locals declared inside the loop** (`c`, `e`) are re-initialised on every iteration.
- **The function must never return.** Falling off the end of a FreeRTOS task function is an error. A task that wants to end calls `vTaskDelete(NULL)`.

---

## 4. What a "Wake-up" Really Is

Each task owns a private stack. Its program counter, local variables and call chain all live there (and in the saved CPU registers). When the task blocks, the scheduler saves that state. When the task becomes ready and is picked again, the state is restored and the task **resumes mid-function**.

Trace of the main loop of `echo_task`:

```mermaid
sequenceDiagram
    participant T as echo_task
    participant S as Scheduler
    participant N as lwIP / network

    T->>S: netconn_accept() blocks (up to ECHO_POLL_MS)
    Note over T: Not ready. Other tasks run.
    N-->>S: client connects (or timeout expires)
    S->>T: task is Ready, then picked
    Note over T: Resumes INSIDE netconn_accept,<br/>which now returns
    T->>T: sup_checkin(), serve(c), close, delete
    T->>S: loops back, netconn_accept() blocks again
```

The task is **never restarted from the top**. The only thing that "wakes" it is a blocking call returning: its timeout expired, or the event it waited for arrived.

---

## 5. Why Every Loop Iteration Must Block

A task that never blocks spins forever and **starves lower-priority tasks** (and the supervisor check-in logic that depends on them). In `echo_task` the block comes from `netconn_accept` with a receive timeout:

- `netconn_set_recvtimeout(listener, ECHO_POLL_MS)` ([tcp_echo.c:106](../../app/demos/tcp_echo.c#L106)) makes `netconn_accept` return `ERR_TIMEOUT` when nobody connects.
- The loop then reaches `sup_checkin(sup_id)` regularly, even when the network is idle.
- The supervisor deadline passed in `demo_start` (`sup_register("echo", 8000U)`) must exceed the longest silence: one accept/recv timeout plus one blocked write.

The error path follows the same rule: if `netconn_listen` fails, the task parks in its own `for (;;)` that checks in and calls `vTaskDelay(1000)`. It never busy-spins and never returns.

---

## 6. Summary Cheat Sheet

| Concept | Rule |
|---|---|
| Task function | Entry point, entered **once**, never returns |
| `xTaskCreate*` | Prepares stack + TCB, marks Ready, **does not run** the function |
| First run | When the scheduler first picks the task (after `vTaskStartScheduler()`) |
| Code above `for (;;)` | Runs **once** per task lifetime |
| Code inside `for (;;)` | Runs repeatedly, **resuming** after each blocking call |
| Wake-up | A blocking call returns. The function is **not** restarted |
| Stack variables | Persist across blocking calls; per-iteration locals are re-initialised each loop |
| Needed in every loop | At least one blocking call (delay, accept, queue/semaphore wait, notify) |
| Ending a task | `vTaskDelete(NULL)`, never `return` |

---

## 7. Related Reading

- [07-freertos-tasks-generic.md](07-freertos-tasks-generic.md): TCB anatomy, state lists, tick/PendSV flow.
- [08-freertos-eco-connect-apis.md](08-freertos-eco-connect-apis.md): which kernel APIs each Eco-Connect task uses.
- [tcp_echo.c](../../app/demos/tcp_echo.c): the worked example.
- [main.c](../../app/main.c): where `demo_start()` and `vTaskStartScheduler()` are called.
