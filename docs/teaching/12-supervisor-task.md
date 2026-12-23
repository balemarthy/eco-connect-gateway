# 12 — Walkthrough: The Supervisor Task (`app/core/supervisor.c`)

## Session Goal
Explain in clear, simple terms how `supervisor_task` works: how it tracks the gateway state, how check-ins and windows relate (`now`, `last`, `window_ms`), how it probes the lwIP `tcpip` thread, and how it feeds the hardware watchdog (IWDG).

Files: [supervisor.c](../../app/core/supervisor.c), [supervisor.h](../../app/core/supervisor.h), [gateway_fsm.c](../../app/core/gateway_fsm.c), [gateway_fsm.h](../../app/core/gateway_fsm.h).

---

## 1. Is the FSM a Singleton?

Not in the classic pattern sense, but the supervisor module behaves like a single instance.

| Step | Where | What it does |
|---|---|---|
| **Creation (allocation)** | `static gw_fsm_t fsm;` at [supervisor.c:42](../../app/core/supervisor.c#L42) | The object exists from program start, in `.bss`, zero-filled by the startup code. No function is called. |
| **Initialisation** | `gw_fsm_init(&fsm)` at [supervisor.c:165](../../app/core/supervisor.c#L165), inside `sup_start()` | Sets the fields to their start values (state `GW_IDLE`, flags cleared). |

- The instance has file scope and internal linkage. Other files reach it only through `gw_post()` and `gw_state()`.
- There is no `get_instance()` and no runtime "create if missing" logic.
- Nothing enforces "only once". Calling `sup_start()` twice would re-init the FSM and call `xTaskCreateStatic` again on the same TCB and stack, which corrupts the kernel's task lists. This is a calling convention, not a guard.
- The type `gw_fsm_t` itself is not a singleton: `gw_fsm_init(gw_fsm_t *)` and `gw_fsm_apply(gw_fsm_t *, ev)` take the instance as a parameter, so host tests create as many as they like.

A better name for it: **module-level static instance** (one instance by construction).

Why sharing is safe: only `supervisor_task` touches `fsm` after startup. Other tasks send events through a queue (`gw_post`) and read the state through the `volatile cur_state` mirror (`gw_state`). That is thread confinement plus a one-way mirror, not a locked shared object.

---

## 2. What `supervisor_task` Does

One loop, two jobs ([supervisor.c:98](../../app/core/supervisor.c#L98)):

1. **Track the gateway state** (IDLE, SAMPLING, CONNECTED, REPORTING, FAULT) from events other tasks post.
2. **Keep the watchdog.** Check that every important task is still alive, and feed the hardware watchdog only while they all are.

### Two background ideas

**Check-ins.** Each long-running task calls `sup_register("name", window_ms)` once ("I promise to report in at least every `window_ms`"), then calls `sup_checkin(id)` from its loop. That call only stores the current tick count in `entries[id].last` ([supervisor.c:61-65](../../app/core/supervisor.c#L61-L65)). A hung task stops updating it.

**The IWDG.** The independent watchdog is a hardware countdown. If nobody feeds it within 2000 ms (`SUP_IWDG_TIMEOUT_MS`), the chip resets. The supervisor is the only code that feeds it. The supervisor never resets the board itself: it just stops feeding.

### The loop in one picture

```text
every ~250 ms (or sooner when an event arrives):
  1. take events from the queue  ->  update the state machine
     (also: no client for 10 s   ->  REPORT_IDLE)
  2. poke the tcpip thread       ->  its callback checks in for it
  3. any task past its window?   ->  log it, FSM = FAULT, tripped = true
  4. still healthy?              ->  feed the watchdog; else stop, and the chip resets
```

### Setup, runs once

```c
TickType_t last_report = 0U;   /* when a client was last served */
bool tripped = false;          /* sticky: set once a stall is seen */
iwdg_start(SUP_IWDG_TIMEOUT_MS);
```

With `SUP_USE_IWDG` set to 0 (`WATCHDOG=0`), the watchdog calls are compiled out and the rest still works.

### Step 1: process events

```c
if (xQueueReceive(ev_q, &e, pdMS_TO_TICKS(SUP_PERIOD_MS)) == pdPASS) {
    do {
        if (e == GW_EV_REPORT) last_report = xTaskGetTickCount();
        apply(e);
    } while (xQueueReceive(ev_q, &e, 0) == pdPASS);
}
```

- Other tasks send events with `gw_post()`: the sensor task posts `READING_OK` / `READING_FAIL`, the network code `LINK_UP` / `LINK_DOWN`, the HTTP and serial tasks `REPORT`.
- The first `xQueueReceive` waits up to 250 ms (`SUP_PERIOD_MS`). If an event arrives the task wakes at once. If not, it times out and carries on. **The wait is the loop's heartbeat**: the body runs at least every 250 ms with no separate timer.
- The inner loop drains any other waiting events with zero wait.
- `apply()` ([supervisor.c:88](../../app/core/supervisor.c#L88)) runs the pure-C FSM, logs `OLD -> NEW (event)` when the state changes, and copies the state to `cur_state`.

The FSM keeps a few flags (`have_reading`, `link_up`, `reporting`, `stalled`, `fail_run`) and derives the state from them in priority order:

| Priority | Condition | State |
|---|---|---|
| 1 | stalled task, or 3 failed readings in a row | **FAULT** |
| 2 | no reading yet | **IDLE** |
| 3 | link down | **SAMPLING** |
| 4 | otherwise, client served recently / not | **REPORTING** / **CONNECTED** |

**Step 1b, "no client for 10 s".** Nothing posts an event for "nobody for a while", so the supervisor makes that event itself. If the FSM is reporting and the last report is older than `GW_REPORT_IDLE_MS` (10 s), it applies `GW_EV_REPORT_IDLE`. This is why the 250 ms heartbeat matters: it is what notices time passing.

### Step 2: probe the lwIP thread

```c
if (tcpip_id != SUP_INVALID)
    tcpip_try_callback(tcpip_alive, NULL);
else if (net_stack_ready())
    tcpip_id = sup_register("tcpip", SUP_TCPIP_WINDOW);   /* 3000 ms */
```

The lwIP `tcpip` thread is not our code and cannot call `sup_checkin` itself, so the supervisor probes it (details in section 4). Before the network is up there is nothing to probe. The first time `net_stack_ready()` is true, the supervisor registers "tcpip" with a 3000 ms window.

### Step 3: check everyone's check-ins

```c
for each registered entry:
    if ((now - entries[i].last) > entries[i].window_ticks) {
        all_ok = false;
        if (!tripped) LOG_E("task %s missed", name);   /* logged once only */
    }
if (!all_ok && !tripped) {
    tripped = true;
    apply(GW_EV_TASK_STALL);        /* sets stalled, so the FSM goes to FAULT */
}
```

FAULT from a stall is sticky: only a reset clears `stalled`.

### Step 4: feed only while healthy

```c
if (!tripped) iwdg_feed();
```

The whole safety mechanism rests on this one line. While healthy, the watchdog is fed every ~250 ms and never reaches 2 s. Once `tripped`, feeding stops and the hardware resets the board within 2 s of the last feed.

### Design notes

- **Low priority on purpose** (`tskIDLE_PRIORITY + 1`). If the supervisor cannot even get the CPU, the system is overloaded and a reset is the right outcome.
- **Events are non-blocking.** `gw_post` uses `xQueueSend(..., 0)`: if the queue (16 deep) is full the event is dropped, so a busy sender can never stall on the supervisor.
- **Timing budget.** 250 ms loop vs 2000 ms watchdog gives about 8 passes of slack. One late pass does not cause a reset.
- **A task's window is its contract with the supervisor.** It must exceed that task's longest legitimate gap between check-ins.

---

## 3. `now`, `last` and `window_ms`

All three are measured in **FreeRTOS ticks**. `configTICK_RATE_HZ` is 1000 ([FreeRTOSConfig.h](../../app/FreeRTOSConfig.h)), so **1 tick = 1 ms**. The tick counter is 32-bit, starts at 0 at boot and wraps after about 49.7 days.

### What each value is

| Name | Where it lives | Who writes it | Meaning |
|---|---|---|---|
| `window_ms` | argument of `sup_register` | the task, once | The longest silence the task may have, in ms |
| `window_ticks` | `entries[i].window_ticks` | `sup_register`, once, via `pdMS_TO_TICKS` | The same, in ticks. Never changes afterwards. |
| `last` | `entries[i].last` | `sup_register` (initial value) and every `sup_checkin` | Tick count of the latest check-in |
| `now` | local in `supervisor_task` ([supervisor.c:123](../../app/core/supervisor.c#L123)) | the supervisor, once per pass | Tick count when this pass started |

`last` is `volatile` because other tasks write it while the supervisor reads it. `now` is sampled once per pass and reused for every comparison in that pass, so every task is judged against the same instant.

### The relationship

```text
age     = now - last          how long the task has been silent
healthy = age <= window_ticks
missed  = age >  window_ticks
```

Example with `window_ms = 8000` and a check-in at tick 10 000 (`last = 10000`):

| Supervisor pass at `now` | `age = now - last` | Result |
|---|---|---|
| 10 250 | 250 | OK |
| 14 000 | 4 000 | OK |
| 18 000 | 8 000 | OK (not greater than the window) |
| 18 250 | 8 250 | **missed** (8 250 > 8 000) |

If the task checks in again at tick 15 000, `last` becomes 15 000 and the age restarts from about 0. The window is a **deadline that every check-in pushes forward**.

### Why subtraction

The code is `(now - entries[i].last) > window_ticks`, not `now > last + window_ticks`. Both operands are unsigned 32-bit, and unsigned subtraction stays correct across wraparound. If `last = 4 294 967 000` and the counter wraps to `now = 200`, then `200 - 4294967000` modulo 2^32 is 496, the true elapsed time. The addition form would overflow and give a wrong answer.

### Where the numbers meet

- **At registration** `last` is set to the current tick ([supervisor.c:54](../../app/core/supervisor.c#L54)), so a new task gets a full window to reach its first check-in.
- **The window must exceed the longest legitimate gap** between check-ins in that task's loop (longest blocking call plus longest piece of real work).
- **Detection is not instant.** The supervisor looks every ~250 ms, so a miss is noticed up to 250 ms after the window expires.
- **Worst case from a task's last check-in to reset:** about `window + up to 250 ms + up to 2 s` (the IWDG resets 2000 ms after its last feed).

### The `last > now` race (fixed 2026-12-23)

`now` is sampled once per pass, before step 2, and used later in the check loop. If something checks in after `now` was sampled and a tick boundary has passed, then `last > now`. The old check `(now - last) > window_ticks` wrapped to about 4.29 billion, which is greater than any window, so the supervisor saw a false "missed", tripped permanently, and the watchdog reset the board.

- It needs a tick boundary between sampling `now` and the check loop while another task or the tcpip callback checks in. The tick that wakes a task blocked in `vTaskDelay()` is exactly such a boundary, and the supervisor is the lowest-priority task, so it is preempted right there.
- A related case: `sup_register("tcpip", ...)` in step 2 stamps `last` with a tick newer than `now` in the same pass.

**Fix:** the check moved into [sup_window.h](../../app/core/sup_window.h) as `sup_window_missed(now, last, window)`. The elapsed time is still `now - last` modulo 2^32, so tick wraparound stays correct. A result in the upper half of the range (above `0x7FFFFFFF`) means `last` is ahead of `now`, and that entry counts as fresh. This holds while every window is below 2^31 ticks (about 24.8 days at 1 kHz). `supervisor.c` asserts at compile time that `TickType_t` is 32 bits.

**Test:** [tests/test_supervisor.c](../../tests/test_supervisor.c), 24 checks: ordinary windows, `last` ahead of `now`, the tick wraparound, the half-range boundary, a whole preempted pass, and a sweep of every offset within two windows at seven base points. Built against the old check, 13 of the 24 fail; with the fix, all pass.

Status: **fixed and host-tested; not reproduced on the board** (the race was found by reading the code).

---

## 4. Is the tcpip Callback lwIP Code?

**Partly.** The mechanism is lwIP's, and the function it runs is ours.

| Piece | Whose code | Where |
|---|---|---|
| `tcpip_try_callback()` | **lwIP** | declared in [lwip/tcpip.h:82](../../third_party/lwip/src/include/lwip/tcpip.h#L82), defined in [tcpip.c:350](../../third_party/lwip/src/api/tcpip.c#L350) |
| The `tcpip` thread that runs callbacks | **lwIP** | same file; the case that runs them is at [tcpip.c:199](../../third_party/lwip/src/api/tcpip.c#L199) |
| `tcpip_alive()` | **ours** | [supervisor.c:82](../../app/core/supervisor.c#L82); it only calls `sup_checkin(tcpip_id)` |

lwIP is not modified for this. The supervisor uses a normal public lwIP API.

How it works (from the lwIP source):

1. `tcpip_try_callback(fn, ctx)` takes a small message from an lwIP memory pool (`MEMP_TCPIP_MSG_API`), marks it `TCPIP_MSG_CALLBACK`, stores `fn` and `ctx`, and posts it to the tcpip thread's mailbox with the non-blocking `sys_mbox_trypost`.
2. It returns `ERR_MEM` if the pool is empty or the mailbox is full, otherwise `ERR_OK`. It never blocks the supervisor.
3. The tcpip thread fetches messages from its mailbox. When it gets this one, it calls `fn(ctx)` **inside the tcpip thread**, not in the supervisor task.

```mermaid
sequenceDiagram
    participant S as supervisor_task
    participant M as tcpip mailbox
    participant T as lwIP tcpip thread

    S->>M: tcpip_try_callback(tcpip_alive) (non-blocking post)
    Note over S: returns at once, goes on to step 3
    T->>M: fetch next message
    M-->>T: TCPIP_MSG_CALLBACK
    T->>T: tcpip_alive() runs in the tcpip thread
    T->>S: sup_checkin(tcpip_id) updates entries[tcpip].last
```

Why it is a real health check: the check-in only happens if the tcpip thread is actually running and draining its mailbox. If the thread is stuck (deadlock, blocked on a lock, starved), the message sits unprocessed and `entries[tcpip].last` stops advancing.

The supervisor ignores the return value (`(void)tcpip_try_callback(...)`). A failed post (`ERR_MEM`) only means no check-in on that pass. It posts about every 250 ms against a 3000 ms window, giving roughly 12 attempts before a miss is declared, so one dropped probe is harmless.

---

## 5. Cheat Sheet

| Concept | Rule |
|---|---|
| `fsm` | One static instance (module-level), allocated at load, initialised in `sup_start()` |
| Loop period | ≤ 250 ms (`SUP_PERIOD_MS`), driven by the queue-receive timeout |
| Check-in | `last = now tick`, set by `sup_register` and `sup_checkin` |
| Miss test | `(now - last) > window_ticks` (unsigned, wrap-safe) |
| On miss | log once, `GW_EV_TASK_STALL`, `tripped = true`, FSM = FAULT (sticky) |
| Watchdog | fed every pass while `!tripped`; reset within 2 s of the last feed |
| tcpip probe | `tcpip_try_callback(tcpip_alive)`: lwIP API, our callback, runs in the tcpip thread |
| Open issue | possible false stall when `last > now` (section 3) |

---

## 6. Related Reading

- [06-end-to-end-code-flow.md](06-end-to-end-code-flow.md): where the supervisor sits in the boot sequence and the supervisor FSM.
- [05-lwip-architecture.md](05-lwip-architecture.md): the `tcpip` thread, mailbox and core locking.
- [10-task-function-lifecycle.md](10-task-function-lifecycle.md) and [11-task-function-lifecycle-generic.md](11-task-function-lifecycle-generic.md): how a task function runs.
