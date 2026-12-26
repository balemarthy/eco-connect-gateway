# 21 — Bug: a Slow HTTP Client Resets the Board (and the `netconn_write` Trap Found While Fixing It)

| | |
|---|---|
| Owner | Vamsi |
| Logged | 2026-12-26 |
| Scope | `app/http/http_server.c` (bug 1); `app/demos/tcp_echo.c` and `app/ota/ota_http.c` (bug 2) |
| Reader | someone who knows what a task is and what the watchdog does (notes 12 and 18), nothing more |
| Found | 2026-12-26: bug 1 by reading the code while preparing the mentee session; bug 2 the same day, while writing the fix for bug 1 |
| Evidence | bug 1: code reading plus timing arithmetic, **not reproduced on the board**. Bug 2: shown on the host by running lwIP's own `api_lib.c` (verification log); **not reproduced on the board** |
| Fix | **applied on branch `fix/http-deadline-netconn-write`** (commit `fc140d0`, not merged). Built for 6 variants with `arm-none-eabi-gcc` 13.3.1, no warnings in our code; host tests pass; **not run on a board**. Patch: [patches/21-http-deadline-and-netconn-write.diff](patches/21-http-deadline-and-netconn-write.diff) (applies at `d27efd4`). Plain-words explanation of every change: [note 24](24-the-fix-in-plain-words-and-reading-order.md) |
| Line numbers | sections 3-7 and 9.3 point at the code **before** the fix (branch `feat/mbedtls-signed-ota`) |
| Story rule | both bugs are real findings in this repo. The order of events in sections 9.1 and 9.5 is what happened. |

---

## 1. The bug in one paragraph

The web server task tells the supervisor "I am alive" only when a new connection arrives. While it serves a connection it says nothing. A client that sends its request very slowly, one byte every couple of seconds, keeps the server busy without ever triggering a timeout, because each new byte restarts the 3-second wait. After 8 seconds of silence, the supervisor decides the web server has hung, stops feeding the hardware watchdog, and about two seconds later the watchdog resets the whole board. **Anyone on the network with a laptop and a ten-line script can reboot the gateway, as often as they like.**

---

## 2. The same story with a shop (use this in class)

- The shop has **one clerk at the counter** (the HTTP task) who serves one customer at a time.
- The **manager** (the supervisor) walks past every quarter of a second. Each clerk has promised to **wave at least once every 8 seconds**. As long as everyone waves on time, the manager keeps pressing the "all is well" button (feeding the watchdog).
- If anyone misses their wave, the manager stops pressing the button, and **two seconds later the building alarm resets everything**, every clerk included. That is the right thing to do when a clerk has really collapsed.
- Our clerk only waves **when a new customer walks in**.
- The clerk's rule for a slow customer: "If you say nothing for 3 seconds, I'll send you away."
- A customer walks in and says one letter every 2.5 seconds: "G ... E ... T ...". The 3-second rule never fires: there is always a new letter before 3 seconds pass. The clerk stands there listening, and never waves.
- 8 seconds later the manager sees no wave and stops pressing the button. The alarm resets the building.

The clerk was not broken. The waving rule was. **The task was healthy but could not prove it.**

---

## 3. The three facts in the code

**Fact 1: the only check-in is after `accept`.** [http_server.c:131-140](../../app/http/http_server.c#L131-L140):

```c
for (;;) {
    struct netconn *c = NULL;
    err_t e = netconn_accept(listener, &c);   /* returns on a new client, or every 1 s */
    sup_checkin(sup_id);                       /* <- the ONLY check-in in the loop */
    if (e == ERR_OK) {
        serve(c);                              /* <- can take as long as the client wants */
        (void)netconn_close(c);
        (void)netconn_delete(c);
    }
}
```

**Fact 2: the 3-second timeout is per receive, not per request.** [http_server.c:76](../../app/http/http_server.c#L76) sets it once. Then `read_request()` loops for as long as bytes keep coming, [lines 45-66](../../app/http/http_server.c#L45-L66):

```c
while (pr == HTTP_PARSE_INCOMPLETE) {
    struct netbuf *nb = NULL;
    if (netconn_recv(c, &nb) != ERR_OK) {      /* waits up to 3 s for the NEXT bytes */
        return HTTP_PARSE_INCOMPLETE;
    }
    ... copy, parse, loop again ...
}
```

Each `netconn_recv()` starts a fresh 3-second wait. Nothing limits the total time.

The 1024-byte request buffer does not save us. When it fills, the server answers 413 ([line 63-64](../../app/http/http_server.c#L63-L64)), but at one byte every 2.5 s, filling it takes over 40 minutes.

**Fact 3: the supervisor turns one late task into a reset.**
- The HTTP task registered an 8000 ms window ([http_server.c:145](../../app/http/http_server.c#L145)).
- The supervisor checks every 250 ms ([supervisor.h:25](../../app/core/supervisor.h#L25)). A task counts as missed when more than its window has passed since its last check-in ([sup_window.h:36](../../app/core/sup_window.h#L36)).
- On the first miss it logs, moves the state machine to FAULT and **stops feeding the watchdog for good** ([supervisor.c:137-158](../../app/core/supervisor.c#L137-L158)).
- The watchdog was started with 2000 ms nominal ([supervisor.h:26](../../app/core/supervisor.h#L26)), which is 1.36 to 3.76 s in reality because the LSI clock varies (note 18, section 8.1).

Each fact on its own is reasonable. The bug is the combination.

---

## 4. The timeline, with numbers

A client sends one byte every 2.5 s:

| Time after connect | What happens |
|---|---|
| 0 s | `netconn_accept()` returns; `sup_checkin()` (last check-in) |
| 0, 2.5, 5.0, 7.5, 10.0 ... s | one byte arrives each time; each `netconn_recv()` returns well inside its 3 s |
| about 8.0-8.25 s | the first supervisor pass with more than 8000 ms since the check-in: `task http missed`, FAULT, feeding stops |
| about 8.0 s | the last feed (the pass before the trip) |
| about 9.4-11.8 s | the watchdog fires (last feed + 1.36 to 3.76 s): **the board resets** |

What the console (USART2) should show, from the log formats in the code ([log.c:81](../../app/log/log.c#L81), [supervisor.c:142, 150](../../app/core/supervisor.c#L142), [gateway_fsm.c:6-12](../../app/core/gateway_fsm.c#L6-L12)):

```
[E][sup] task http missed
[I][fsm] <state> -> FAULT (task_stall)
[E][sup] watchdog will reset the board

Eco-Connect boot
[I][main] boot
[W][main] last reset by the watchdog
```

This is the expected output from reading the code. **It has not been captured on a board yet.** Capturing it is the first on-board task (section 8).

---

## 5. Why it matters

- **Who can trigger it:** any device that can open a TCP connection to port 80. There is no login.
- **How often:** every time. A script in a loop keeps the gateway rebooting.
- **What is lost on each reset:** everything in RAM: the latest reading, the RAM tail behind `/log`, counters, and any OTA download in progress.
- **Even without the reset**, one slow client blocks everyone else, because the server handles one connection at a time.
- **The name of the pattern:** this is the "slowloris" technique: hold a server busy by sending a request very slowly. On a PC server it usually only blocks service. Here, combined with a watchdog, it reboots the device.

---

## 6. Why the tests did not catch it

| Part | Tested on the host? |
|---|---|
| HTTP parser and router ([http_router.c](../../app/http/http_router.c)) | yes, 82 checks |
| Supervisor window rule ([sup_window.h](../../app/core/sup_window.h)) | yes, 24 checks |
| The HTTP task loop ([http_server.c](../../app/http/http_server.c)) | **no**, it needs lwIP and FreeRTOS |

Every unit is correct on its own. The bug lives in the timing *between* units, in the one file that has no host test. **Lesson for the book: unit tests prove the parts; they say nothing about how long the parts take when a real network is attached.**

---

## 7. What is not affected, and why (show both loops side by side)

**The serial protocol task** checks in after every read ([proto_task.c:129-130](../../app/proto/proto_task.c#L129-L130)), and its read returns at least once a second. However slowly bytes arrive, it is never silent longer than about one second plus one chunk of work. Its window is 3000 ms.

**The TCP echo demo**, which you taught before this session, checks in after every receive ([tcp_echo.c:50-51](../../app/demos/tcp_echo.c#L50-L51)) and counts idle time. Its comment at [tcp_echo.c:126](../../app/demos/tcp_echo.c#L126) even states the reasoning: "longest silence: one recv/accept timeout plus one blocked write". The echo demo got the check-in right. It has a different bug (section 9).

---

## 8. The fix

The fix is applied on the branch `fix/http-deadline-netconn-write` (commit `fc140d0`). `git diff feat/mbedtls-signed-ota fix/http-deadline-netconn-write -- app/` shows it, and the same change is kept as a patch file: [patches/21-http-deadline-and-netconn-write.diff](patches/21-http-deadline-and-netconn-write.diff). Note 24 explains each change in plain words. The code below is the final version.

### Fix A: a total deadline, and a check-in after the read (this alone fixes bug 1)

```c
#define HTTP_REQUEST_DEADLINE_MS 5000U      /* in http_server.h: whole request; well inside the 8 s window */

static http_parse_t read_request(struct netconn *c, http_request_t *req, bool *got_any)
{
    ...
    const TickType_t start  = xTaskGetTickCount();
    const TickType_t budget = pdMS_TO_TICKS(HTTP_REQUEST_DEADLINE_MS);

    while (pr == HTTP_PARSE_INCOMPLETE) {
        TickType_t used = xTaskGetTickCount() - start;
        if (used >= budget) {
            return HTTP_PARSE_INCOMPLETE;   /* too slow overall: the caller answers 408 */
        }
        /* wait at most for what is left; never 0, which means "wait forever" in lwIP */
        netconn_set_recvtimeout(c, (int)((budget - used) * portTICK_PERIOD_MS));
        ... netconn_recv() as before ...
    }
}

/* in serve(): */
    http_parse_t pr = read_request(c, &req, &got_any);
    sup_checkin(sup_id);                    /* the read is over: this task is alive */
```

Three details, each worth a minute in class:

1. **Budget, not per-call timeout.** Each receive waits only for what is left of the 5 seconds, so the whole request can never take longer than 5 s.
2. **Never pass 0.** In this lwIP port a receive timeout of 0 means *wait forever*. See `third_party/lwip/contrib/ports/freertos/sys_arch.c`, lines 396-398: `if (!timeout_ms) xQueueReceive(..., portMAX_DELAY)`. The `used >= budget` check before the call guarantees at least 1 ms is left.
3. **Check in after the read.** The task proves it is alive at the moment it has done its slow part.

The slow client now gets `408 Request Timeout` after about 5 s, the console shows `[W][http] rejected request: 408` ([http_server.c:107](../../app/http/http_server.c#L107)), and the board stays up.

`HTTP_RECV_TIMEOUT_MS` in [http_server.h:10](../../app/http/http_server.h#L10) was used only by the old per-receive timeout. The fix removes it and puts `HTTP_REQUEST_DEADLINE_MS` in the header in its place.

### Fix B: make the write and the close bounded too (hardening)

After the read, `serve()` writes the answer and the loop closes the connection. Today both calls can block:

- `netconn_write()` without a send timeout blocks until lwIP has taken all the bytes. Normally that is immediate (the largest answer, 256 + 1536 bytes, is smaller than the 2920-byte send buffer, [lwipopts.h:70](../../middleware/lwip_port/lwipopts.h#L70)), but under memory pressure it can wait.
- `netconn_close()` can wait up to 20 s when lwIP is short of memory to send the FIN: `LWIP_TCP_CLOSE_TIMEOUT_MS_DEFAULT` is 20000 (`third_party/lwip/src/include/lwip/opt.h`, line 2100), used in `api_msg.c` lines 1032-1044. **If a send timeout is set, lwIP uses that instead** (line 1035).

So Fix B sets a 1 s send timeout and sends the header and body in **one** call that reports how many bytes it took. (The first draft used 2 s; section 9.5 explains why it became 1 s.)

```c
#define HTTP_SEND_TIMEOUT_MS 1000

static bool send_response(struct netconn *c, const char *hdr, size_t hlen, const char *body, size_t blen)
{
    struct netvector v[2] = { { hdr, hlen }, { body, blen } };
    size_t written = 0U;
    err_t e = netconn_write_vectors_partly(c, v, (blen > 0U) ? 2U : 1U, NETCONN_COPY, &written);
    return e == ERR_OK && written == hlen + blen;
}
```

Why not just keep `netconn_write()` and add the send timeout? That is exactly the trap in section 9.

### Worst-case silence with both fixes

| Stretch between two check-ins | Normally | Longest |
|---|---|---|
| `accept` returns → the read is over (Fix A) | as long as the client takes | 5 s |
| read over → write → close → `accept` returns | under 1 s | write about 2 s (only if lwIP is short of memory) + close about 2 s (only if there is no memory for the FIN) + `accept` 1 s = about 5 s |

A write or close with a 1 s send timeout can last up to about 2 s, because lwIP checks the time only at an ACK or at its 1 s TCP poll (section 9.5). The longest silence is about 5 s, inside the 8 s window. Before the fix, the first stretch had no limit.

---

## 9. Bug 2: the `netconn_write` trap (found while writing Fix B)

### 9.1 What happened

The first draft of Fix B added `netconn_set_sendtimeout(c, 2000)` and kept the two `netconn_write()` calls. That is what the echo demo does, so it looked like the house style. The draft compiled without a warning. Before writing this note, the lwIP source was read to confirm the close timeout. That reading turned up this, in `third_party/lwip/src/api/api_lib.c` (lwIP 2.2.0, inside `netconn_write_vectors_partly`, about lines 1008-1017):

```c
dontblock = netconn_is_nonblocking(conn) || (apiflags & NETCONN_DONTBLOCK);
#if LWIP_SO_SNDTIMEO
  if (conn->send_timeout != 0) {
    dontblock = 1;
  }
#endif
  if (dontblock && !bytes_written) {
    /* This implies netconn_write() cannot be used for non-blocking send, since
       it has no way to return the number of bytes written. */
    return ERR_VAL;
  }
```

And `netconn_write()` is a macro that passes `NULL` for `bytes_written` (`lwip/api.h`, lines 348-349).

**In words:** once a connection has a send timeout, `netconn_write()` returns `ERR_VAL` immediately and sends nothing. The draft of Fix B would have compiled, and on the board **every HTTP answer would have disappeared**. The compiler could not know. Only reading the library showed it.

### 9.2 Proof on the host

A small host program compiled lwIP's real `api_lib.c` (unchanged), with the tcpip-thread side replaced by a stand-in that accepts every byte, and called the API three ways:

```
send_timeout=0    netconn_write        -> 0                     (ERR_OK)
send_timeout=2000 netconn_write        -> -6   (ERR_VAL is -6: nothing sent)
send_timeout=2000 netconn_write_partly -> 0, written=5           (ERR_OK, all 5 bytes)
```

### 9.3 Where this repo already has it

`grep` for `netconn_set_sendtimeout` and `netconn_write(` in `app/`:

| File | Send timeout set | Then calls | Effect on the board (from reading; not reproduced) |
|---|---|---|---|
| [tcp_echo.c:47, 69](../../app/demos/tcp_echo.c#L47) | yes, `ECHO_SEND_MS` 2000 | `netconn_write()` | every echo fails: the client gets nothing back, and the log says `client done: 0 bytes (write failed)` |
| [ota_http.c:118, 38](../../app/ota/ota_http.c#L118) | yes, `OTA_HTTP_TIMEOUT_MS` | `netconn_write()` for the GET request | every download fails before the request is sent (`OTA_GET_IO`) |
| [mqtt_transport_lwip.c:23, 98](../../app/mqtt/mqtt_transport_lwip.c#L23) | yes | `netconn_write_partly(..., &written)` | **correct**: it handles partial writes and `ERR_WOULDBLOCK` |
| [http_server.c:98-99](../../app/http/http_server.c#L98-L99) | no | `netconn_write()` | correct today (no send timeout); would break with a naive Fix B |

Why no test caught it: the OTA host tests cover `ota_http_msg.c` (building and parsing the messages), not `ota_http.c` (the socket calls) ([tests/Makefile:37](../../tests/Makefile#L37)). The echo demo has no host test. Neither has been run on a board in this repo yet (project plan, open item 6).

### 9.4 What the patch does about it

- **Echo demo:** `echo_back()` writes a whole received buffer back within one `ECHO_SEND_MS` (2 s) budget. Before each `netconn_write_partly()` it sets the send timeout to what is left of the budget (never 0), and it checks that all bytes were taken.
- **OTA client:** `netconn_write_partly()` with a check that the whole request was taken.
- **HTTP server:** `send_response()` from Fix B.

### 9.5 A correction to this note (found while building the fix)

The first version of this section said that with a send timeout lwIP treats the write as non-blocking: it "takes what fits in the send buffer right now and returns at once", so a send timeout "means never block". **That was wrong.** The first `echo_back()` and the patch comments were written on that wrong model.

While building the fix and writing note 24, `lwip_netconn_do_writemore()` in `api_msg.c` was read again line by line:

- `api_lib.c` line 1011 treats a send timeout as "don't block", but only to decide whether to refuse with `ERR_VAL` (and for one assertion, line 1071). That is the bug 2 finding, and it stands.
- `api_msg.c` line 1664 decides again, from the API flags only. A send timeout is not an API flag, so **the write waits** for room in the send buffer.
- Every time lwIP tries the write again (after an ACK, `sent_tcp`, line 410, or at the TCP poll, `poll_tcp`, line 368), it checks whether the send timeout has passed (lines 1667-1676). If it has, it returns what it wrote so far (`ERR_OK` with fewer bytes) or `ERR_WOULDBLOCK` if nothing was written.
- The poll runs every `NETCONN_TCP_POLL_INTERVAL` (2, line 60) × `TCP_SLOW_INTERVAL` (500 ms) = 1 s.

So a send timeout of N ms means **"wait for room, but give up after N ms, or up to 1 s later"**. Three things changed as a result:
1. `echo_back()` was rewritten with one budget per received buffer (above).
2. `HTTP_SEND_TIMEOUT_MS` went from 2000 to 1000. With 2000, the worst case after the check-in would have been write 3 s + close 3 s + `accept` 1 s = 7 s, too close to the 8 s window.
3. The code comments now describe the real behaviour.

The MQTT transport was right under the real model too: there, `ERR_WOULDBLOCK` means "the send timeout passed and nothing was sent, try again later" ([mqtt_transport_lwip.c:102](../../app/mqtt/mqtt_transport_lwip.c#L102)).

---

## 10. Lessons (book material)

1. **A healthy task must be able to prove it is healthy.** Put the check-in where the waiting happens, not only at the top of the loop.
2. **Timeouts per call are not timeouts per job.** If the job is "one request", the deadline must be for one request.
3. **0 can mean forever.** Read what your RTOS port does with a zero timeout before you compute one.
4. **The watchdog magnifies.** A slow path that would only delay a PC server reboots a device that has a strict watchdog. Size every window against the worst case of the code it watches.
5. **Compiling proves syntax, not behaviour.** The first draft of the fix compiled cleanly and would have broken every response.
6. **Read the library you call.** One option (`send_timeout`) silently changes what another call (`netconn_write`) does.
7. **Same pattern, same bug.** When you find a mistake, `grep` for the pattern. Here it found two more places.
8. **A library can decide the same thing twice.** lwIP decides "block or not" once in `api_lib.c` and again in `api_msg.c`, and the two answers differ. The first reading found the first place and stopped (section 9.5).

---

## 11. Mentee exercise (a teaching exercise, not an incident)

Give mentees the firmware at `c519987` and this instruction: "Run `python3 tools/http_trickle.py <board-ip>` and watch the console. Explain why the board reboots, and fix it without making the supervisor window longer." Hints, in order, only if they are stuck:
1. Which tasks are named in the log line before the reset?
2. Where does that task call `sup_checkin()`?
3. How long can `serve()` take?

The second exercise: "The echo demo never echoes anything. Find out why." (Bug 2.) Hint: read `netconn_write` in `third_party/lwip/src/include/lwip/api.h`, then follow it into `api_lib.c`.

---

## 12. Test plan on the board (to do; nothing below has been run)

| # | Test | Expected now (`c519987`) | Expected with the patch |
|---|---|---|---|
| 1 | `python3 tools/http_trickle.py 192.168.1.50` | console shows `task http missed`, the board resets about 1.4-3.8 s later, the next boot logs `last reset by the watchdog` | answer `HTTP/1.1 408 Request Timeout` at about 5 s; no reset |
| 2 | `curl -i http://192.168.1.50/temp` | 200 with the reading | same (proves Fix B still sends answers) |
| 3 | `make DEMO=tcp_echo`, then `ncat 192.168.1.50 7` and type a line | nothing echoed; log `client done: 0 bytes (write failed)` | the line comes back |
| 4 | `make DEMO=ota`, start an update from a PC HTTP server | download fails at once (`OTA_GET_IO`) | download proceeds |
| 5 | ten `curl` requests in a row while test 1 runs | blocked until the trickle connection ends (or the board resets) | served after the 408 |

Write down what actually happens, even if it differs from this table. That record becomes the story for the article.

---

## 13. Verification log

| Claim | How it was checked |
|---|---|
| Check-in only after `accept`, per-receive timeout, 8000 ms window | read [http_server.c](../../app/http/http_server.c) at `c519987` |
| Supervisor trip and stop-feeding logic, 250 ms period, 2000 ms watchdog | read [supervisor.c](../../app/core/supervisor.c), [supervisor.h](../../app/core/supervisor.h), [sup_window.h](../../app/core/sup_window.h) |
| Timeout 0 = wait forever | `third_party/lwip/contrib/ports/freertos/sys_arch.c`, lines 396-398 |
| `netconn_write` + send timeout = `ERR_VAL` | read `api_lib.c` and `api.h`; then ran `api_lib.c` (unchanged) on the host with stubbed tcpip-thread functions: results in 9.2 |
| A write with a send timeout waits, at most the timeout + up to 1 s | read `api_msg.c` lines 1664-1790 (`lwip_netconn_do_writemore`), 360-368 and 401-410 (`poll_tcp`, `sent_tcp`), line 60 (poll interval). **Corrected** 2026-12-26: the first reading said "never blocks" (section 9.5). From reading, not measured |
| Close waits only when there is no memory for the FIN: up to 20 s, or the send timeout if set | `opt.h` line 2100; `api_msg.c` lines 1027-1056; `LWIP_SO_LINGER` is 0 (`opt.h` line 2086) |
| The fix | applied on `fix/http-deadline-netconn-write` (`fc140d0`). Clean builds with Arm GNU Toolchain 13.3.Rel1 of `DEMO=none`, `tcp_echo`, `mqtt`, `ota`, `ota OTA_VERIFY=signed`, `ota OTA_STORE=ram`: all succeed, 6 warnings each, all in vendored ST HAL, the same as before the fix. Flash +88 to +160 bytes, RAM unchanged (note 24, section 7). `objdump` shows `NULL` as the 5th argument before and `&w` after. `make test`: 1053 checks pass. **Not run on a board** |
| `tools/http_trickle.py` | run against two local mock servers: one with only a per-receive timeout (answered only after all 37 bytes) and one with a total deadline (answered 408 at the deadline) |
| Console lines in section 4 | assembled from the log formats in the code, not captured |
