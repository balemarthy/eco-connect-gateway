# 24 — The Fix in Plain Words, and What to Read in Which Order

| | |
|---|---|
| Owner | Vamsi |
| Logged | 2026-12-26 |
| Branch | `fix/http-deadline-netconn-write` (from `feat/mbedtls-signed-ota` at `d27efd4`); code commit `fc140d0` |
| Status | applied and **built** (6 firmware variants, no errors, no warnings in our code); host tests pass; **not run on a board**; not merged |
| Reader | you, before you teach note 21. You need nothing beyond notes 12 and 18 |
| Story rule | everything in section 5 happened today, in that order |

---

## Part 1: What to read

### 1.1 "Note 18" means a file

Yes, the note numbers are the documents. **"Note NN" is the file `docs/teaching/NN-<name>.md`** in this repo. Note 18 is `docs/teaching/18-bsp-from-first-principles.md`. The full list of notes is in [docs/teaching/README.md](README.md).

### 1.2 Which branch to have checked out

| You are reading | Check out | Why |
|---|---|---|
| Notes 17 to 23 | `feat/mbedtls-signed-ota` | the line numbers in these notes point at the code **before** the fix |
| This note (24) and the fix itself | `fix/http-deadline-netconn-write` | this note and the fixed code exist only here until the branch is merged |

```sh
git fetch origin
git checkout feat/mbedtls-signed-ota                # for notes 17-23
git checkout fix/http-deadline-netconn-write        # for note 24 and the fixed code
git diff feat/mbedtls-signed-ota fix/http-deadline-netconn-write -- app/   # the fix, before/after
```

The fix changes only four files: `app/http/http_server.c`, `app/http/http_server.h`, `app/demos/tcp_echo.c` and `app/ota/ota_http.c`. Every other file is the same on both branches. So notes 18 and 20 can be read on either branch. Notes 19 and 21 quote `http_server.c` line numbers, and those match only `feat/mbedtls-signed-ota`.

### 1.3 The order, with the code to open next to each note

All paths are from the repo root. Times are for a careful first reading with the code open.

| # | Read (the document) | Open next to it (the code) | Time | You are done when you can… |
|---|---|---|---|---|
| 1 | `docs/teaching/17-session-guide-bsp-http-json-proto.md` | none | 15 min | say what the 2-hour session covers and in which order |
| 2 | `docs/teaching/18-bsp-from-first-principles.md`, sections 0-4 | `bsp/startup_stm32f411retx.s`, `bsp/STM32F411RETX_FLASH.ld`, `bsp/system_stm32f4xx.c`, `bsp/stm32f4xx_hal_conf.h` | 45 min | explain reset → `main()` without notes |
| 3 | `docs/teaching/18-bsp-from-first-principles.md`, sections 5-9 | `bsp/clock.c`, `bsp/hal_timebase_tim.c`, `bsp/stm32f4xx_it.c`, `bsp/iwdg.c`, `bsp/board.c`, `bsp/syscalls.c`, `app/main.c`, `app/FreeRTOSConfig.h` | 45 min | draw the clock tree and the BASEPRI timeline from memory |
| 4 | `docs/teaching/19-http-json-and-the-registry.md` | `app/json/json_writer.c`, `app/json/json_parser.c`, `app/json/json_reading.c`, `app/registry/registry.h`, `app/registry/registry.c`, `app/registry/commands.c`, `app/http/http_router.c`, `app/http/http_response.c`, `app/http/http_server.c` | 40 min | trace `GET /temp` through its 15 hops |
| 5 | `docs/teaching/20-serial-protocol-the-second-door.md` | `app/proto/serial_protocol.c`, `app/proto/proto_task.c`, `tools/proto_frame.py` | 15 min | compute the checksum of one frame by hand |
| 6 | `docs/teaching/12-supervisor-task.md` (only if it is not fresh) | `app/core/supervisor.c`, `app/core/supervisor.h`, `app/core/sup_window.h` | 20 min | explain `now`, `last` and `window_ms` |
| 7 | `docs/teaching/21-bug-slow-http-client-resets-the-board.md` | `app/http/http_server.c` (before), `app/demos/tcp_echo.c` (before), `app/ota/ota_http.c` (before), `app/mqtt/mqtt_transport_lwip.c`, `tools/http_trickle.py` | 30 min | tell the shop story in two minutes |
| 8 | **this note**, Part 2 | the `git diff` from section 1.2; the four fixed files | 30 min | explain each change in one sentence (section 4) |
| 9 | `docs/teaching/22-porting-to-nucleo-f767zi.md`, `docs/teaching/23-sqlite-should-we.md` | none needed | 15 min | answer "F767?" and "SQLite?" in one sentence each |

If you want to go to the source of the two lwIP facts behind the fix (optional, about 30 min):

| Fact | File and lines |
|---|---|
| A receive timeout of 0 means "wait forever" | `third_party/lwip/contrib/ports/freertos/sys_arch.c`, lines 396-398 |
| `netconn_write()` is `netconn_write_partly(..., NULL)` | `third_party/lwip/src/include/lwip/api.h`, lines 348-349 |
| With a send timeout and `NULL` for the byte count: `ERR_VAL`, nothing sent | `third_party/lwip/src/api/api_lib.c`, lines 1008-1018 |
| How long a write with a send timeout waits | `third_party/lwip/src/api/api_msg.c`, lines 1664-1676 (the time check), 360-368 and 401-410 (who calls it again), 60 (poll interval) |
| When `netconn_close()` waits | `third_party/lwip/src/api/api_msg.c`, lines 1027-1056 |

---

## Part 2: The fix in plain words

### 2. The two bugs, in two sentences

1. **A slow client resets the board.** The web server waits for a request without any total time limit, and it only tells the supervisor "I am alive" when a new client arrives, so a client that sends one letter every 2.5 seconds keeps it silent past 8 seconds, and the watchdog resets the board (note 21, sections 1-4).
2. **Three writes send nothing.** In this lwIP version, once a connection has a send timeout, the plain `netconn_write()` call refuses to work (`ERR_VAL`) and sends nothing. The echo demo and the OTA download both use it that way (note 21, section 9).

### 3. Back in the shop (the analogy from note 21)

The clerk (the HTTP task) had two bad rules. The fix changes them.

| Old rule | New rule | Change |
|---|---|---|
| "If you say nothing for 3 seconds, I send you away." Each new letter restarts the 3 seconds. | "You have **5 seconds in total** to finish your sentence." A kitchen timer starts when the customer walks in. | 4.1 |
| The clerk waves at the manager only when a new customer walks in. | The clerk **also waves as soon as the customer has finished talking** (or has been sent away). | 4.2 |
| Handing over the goods could take as long as it takes. | Handing over the goods, and closing the door, each have a short limit. | 4.4 |
| The clerk used a delivery form that the shop's courier silently throws away once a time limit is written on it. | The clerk uses the form **with a "how many items were delivered" box**, and checks it. | 4.5 |

### 4. Each change, and why

#### 4.1 One deadline for the whole request (`read_request`, [http_server.c:44-82](../../app/http/http_server.c#L44-L82))

**What:** when reading starts, the code notes the time. Before each receive it computes how much of the 5 seconds is left, and lets that receive wait only that long. When nothing is left, it stops and the client gets `408 Request Timeout`.

**Why:** the old 3-second timeout was per receive, not per request. The job is "read one request", so the limit must be on the job. The 5 seconds is `HTTP_REQUEST_DEADLINE_MS` in [http_server.h](../../app/http/http_server.h). It is well inside the task's 8-second supervisor window.

#### 4.2 Check in right after the read ([http_server.c:106](../../app/http/http_server.c#L106))

**What:** one line, `sup_checkin(sup_id);`, right after `read_request()` returns.

**Why:** the slow part of serving a client is waiting for the client. Check in when that wait is over, and the task proves it is alive at the moment that matters. Before the fix, its only check-in was after `accept`.

#### 4.3 Never pass 0 as the timeout ([http_server.c:55-59](../../app/http/http_server.c#L55-L59))

**What:** the code checks `used >= budget` and stops **before** computing what is left, so the timeout it passes is always at least 1 ms.

**Why:** in this FreeRTOS port of lwIP, a receive timeout of 0 does not mean "don't wait". It means **"wait forever"** (`sys_arch.c`, lines 396-398). A computed timeout that reaches 0 would bring back the exact bug we are fixing.

#### 4.4 A 1-second send timeout on each connection ([http_server.c:29-33](../../app/http/http_server.c#L29-L33), [104](../../app/http/http_server.c#L104))

**What:** `netconn_set_sendtimeout(c, HTTP_SEND_TIMEOUT_MS)` with `HTTP_SEND_TIMEOUT_MS = 1000`.

**Why:** after the read come two more calls that can wait.
- **The write.** Normally it does not wait at all: the biggest answer (256 + 1536 bytes) fits into the empty 2920-byte send buffer. It waits only if lwIP is short of memory. Without a send timeout, that wait has no limit.
- **The close.** If lwIP has no memory for the closing segment (the FIN), `netconn_close()` waits up to **20 seconds**, or the send timeout if one is set (`api_msg.c`, lines 1027-1056).

**Why 1 second and not 2:** lwIP checks the send timeout only when an acknowledgement arrives or at its TCP poll, which runs every 1 second (section 5). So a 1 s timeout can last up to about 2 s, and a 2 s timeout up to about 3 s. With 2 s, the worst case after the check-in would have been write 3 s + close 3 s + accept 1 s = 7 s. That is too close to the 8 s window. With 1 s it is about 5 s (section 6).

#### 4.5 Send the answer with a call that reports what it sent (`send_response`, [http_server.c:84-96](../../app/http/http_server.c#L84-L96))

**What:** the header and the body go out in **one** call, `netconn_write_vectors_partly()`, which returns how many bytes lwIP took. The function says "sent" only if that equals header + body.

**Why:** with a send timeout set, the old `netconn_write()` returns `ERR_VAL` and sends nothing (bug 2). Keeping it would have made every web answer vanish. "Partly" in the name means *the call tells you how much it sent*, not that it sends only part.

#### 4.6 The echo demo: one budget per received buffer (`echo_back`, [tcp_echo.c:39-65](../../app/demos/tcp_echo.c#L39-L65))

**What:** for each buffer received from the client, `echo_back()` writes every part of it back within one 2-second budget (`ECHO_SEND_MS`). Before each write it sets the send timeout to what is left of the budget. Then it calls `netconn_write_partly()` and checks that all bytes were taken.

**Why:** the old code called `netconn_write()` with a send timeout set, so (bug 2) it echoed nothing. The budget is the same idea as 4.1: one limit for the job, not one per call. The "never 0" rule applies here too: a send timeout of 0 means "no timeout", so the code stops before the budget runs out. Longest silence for the echo task: 1 s receive poll + about 3 s for one `echo_back()` = about 4 s, inside its 8 s window.

#### 4.7 The OTA client: the same one-line trap ([ota_http.c:37-44](../../app/ota/ota_http.c#L37-L44))

**What:** the GET request is sent with `netconn_write_partly()`, and the code checks that all of it was taken.

**Why:** bug 2 again. The OTA client sets a 5 s send timeout, and before the fix every download failed before its first byte was sent. The request is small, so one call is enough.

#### 4.8 A dead constant removed ([http_server.h](../../app/http/http_server.h))

`HTTP_RECV_TIMEOUT_MS` (3000) was used only by the old per-receive timeout, so it is gone. `HTTP_REQUEST_DEADLINE_MS` (5000) takes its place in the header, where the other HTTP setting (`HTTP_PORT`) already lives.

### 5. A correction found while building (true story, today)

Note 21, as first written, said: "with a send timeout set, lwIP treats the write as non-blocking … it means *never block*". The first version of the patch had comments saying the same, and `echo_back()` was written for that model: try, sleep 10 ms, try again.

While preparing this note, I read `lwip_netconn_do_writemore()` in `api_msg.c` again, line by line, to give you exact numbers. It said something different:

- `api_lib.c` (line 1011) treats a send timeout as "don't block", **but only to decide whether to refuse with `ERR_VAL`** (and for one assertion). It does not pass that decision on.
- `api_msg.c` (line 1664) decides again, from the API flags only. A send timeout is not one of them. So the write **does wait** for room in the send buffer.
- On each later attempt (after an ACK, `sent_tcp`, line 410, or at the TCP poll, `poll_tcp`, line 368), it checks whether the send timeout has passed (lines 1667-1676). If it has, it stops and returns the bytes written so far (`ERR_OK` with fewer bytes) or `ERR_WOULDBLOCK` if none.
- The poll runs every `NETCONN_TCP_POLL_INTERVAL` (2) × 500 ms = 1 s (line 60; `TCP_SLOW_INTERVAL` in `tcp_priv.h`).

**In words:** a send timeout means "wait for room, but give up after about this long (up to 1 s more)". It does not mean "never wait". The `ERR_VAL` finding (bug 2) was right; the "never blocks" sentence was wrong.

What changed because of it:
- The code comments now describe the real behaviour.
- `echo_back()` was rewritten on the right model (4.6).
- `HTTP_SEND_TIMEOUT_MS` went from 2000 to 1000 to keep the worst case well inside 8 s (4.4).
- Note 21 section 9.5 records the correction.

The MQTT transport ([mqtt_transport_lwip.c:91-103](../../app/mqtt/mqtt_transport_lwip.c#L91-L103)) was already correct under the real model: `ERR_WOULDBLOCK` there means "the send timeout passed with nothing sent, try again later".

**Lesson for the book:** a library can make the same decision twice, in two files, in two different ways. Read both places.

### 6. The worst case, with the fix

The HTTP task's longest silence between two check-ins:

| Stretch | Normally | Worst case |
|---|---|---|
| `accept` returns (check-in) → the read is over (check-in) | as long as the client takes, at most 5 s | 5 s (receive timeouts are exact to the 1 ms tick) |
| read over (check-in) → write → close → next `accept` returns (check-in) | under 1 s | write ≤ 2 s (only if lwIP is short of memory) + close ≤ 2 s (only if there is no memory for the FIN) + accept ≤ 1 s = about 5 s |

Both are inside the 8 s window. Before the fix, the first stretch had no limit.

### 7. What was checked, and what was not

| Check | Result |
|---|---|
| Firmware build, Arm GNU Toolchain 13.3.Rel1 (`arm-none-eabi-gcc 13.3.1`), clean build of each variant | `DEMO=none`, `tcp_echo`, `mqtt`, `ota`, `ota OTA_VERIFY=signed`, `ota OTA_STORE=ram`: all exit 0. Each has 6 warnings, all in vendored ST HAL files (`stm32f4xx_hal_exti.c`, `_flash_ex.c`, `_pwr.c`, unused parameters), the same 6 as before the fix. **No warnings in our code.** |
| Size change (`text` = flash, before → after) | none 99448 → 99536 (+88); tcp_echo 100068 → 100228 (+160); mqtt 115888 → 115996 (+108); ota 107852 → 107972 (+120); ota signed 130240 → 130360 (+120); ota ram 106728 → 106848 (+120). `data` and `bss` (RAM) unchanged in every variant. |
| Host tests (`make test`) | 10 suites, 1053 checks, all pass. They do not cover the changed files (they need lwIP and FreeRTOS). |
| Which lwIP write each object file calls (`arm-none-eabi-objdump -dr`) | `http_server.o`: `netconn_write_vectors_partly` (before: 2 × `netconn_write_partly`). `tcp_echo.o`, `ota_http.o`: `netconn_write_partly`, before and after. |
| The trap is visible in the binary | before, in `tcp_echo.o`, the 5th argument (`bytes_written`) is stored from `r6`, which is 0 on that path (`cbnz r6` just before): **NULL**. After, it is `sp+36`, the address of the local `w`. Same function, different 5th argument. That is the whole bug. |
| Patch file | [patches/21-http-deadline-and-netconn-write.diff](patches/21-http-deadline-and-netconn-write.diff) regenerated from the final code; `git apply --check` passes on a clean export of `d27efd4` |
| How long a write waits with a send timeout | **from reading the code** (section 5), not measured |
| On a board | **not run.** The test plan is note 21, section 12. |

### 8. Build it yourself

```sh
git checkout fix/http-deadline-netconn-write
make clean && make                  # default firmware   -> build/eco-connect-gateway.elf
make DEMO=tcp_echo                  # echo demo          -> build/demo-tcp_echo/
make DEMO=ota                       # OTA demo           -> build/demo-ota/
make test                           # host tests
```

Each build ends with a size table: `text` is flash, `data` + `bss` is RAM. Compare with section 7.

### 9. How to teach the fix (10 minutes, after the shop story)

1. Show the old `read_request()` loop. Ask: "How long can this take?" (Answer: as long as the client wants.)
2. Show the budget lines (4.1) and the one `sup_checkin` line (4.2). Ask: "Why not just make the supervisor window longer?" (Answer: a longer window still has no limit on the read, and it makes real hangs slower to catch.)
3. Write `timeout = budget - used` on the board. Ask: "What if this is 0?" (4.3)
4. Show the `objdump` lines from section 7: same function, NULL versus `&w`. Ask: "Why did the compiler not warn?" (Answer: NULL is a valid value for that argument; the refusal is a runtime rule inside lwIP.)
5. Tell the correction story (section 5) as it happened. The point: reading the library once was not enough.
