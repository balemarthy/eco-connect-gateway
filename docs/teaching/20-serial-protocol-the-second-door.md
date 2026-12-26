# 20 — The Serial Protocol: the Second Door into the Registry (`app/proto/`)

| | |
|---|---|
| Owner | Vamsi |
| Logged | 2026-12-26 |
| Scope | the 10-minute demo at the end of the session: frame format, checksum by hand, the protocol task, live frames |
| Reader | someone who has just seen HTTP reach the registry (note 19) |
| Verified at | commit `c519987`; every frame below was produced by the repo's C encoder and by `tools/proto_frame.py`, and the two match byte for byte |
| Status | ready for the demo; not run on the board in this session |

The full walkthrough of this module is [02-serial-protocol.md](02-serial-protocol.md) and [low-level/app-proto.md](low-level/app-proto.md). This note is the short version for today's demo, plus the frames to type.

---

## 1. Why a second door

HTTP needs Ethernet, an IP address and a TCP stack. A serial link needs two wires and a ground. On a factory floor, in a car, or on a bench with a broken network, the serial link still works. In this repo it reaches **the same registry** as HTTP, so `GET interval` over serial and `GET /interval` over HTTP give the same answer from the same getter.

---

## 2. The frame, from the outside in

From the header comment, [serial_protocol.h:1-31](../../app/proto/serial_protocol.h#L1-L31):

```
  $  GET S 04 temp  *  52  \r \n
  |  \___________/  |  \/  \___/
  |   inner packet  |  CS   optional, makes a terminal readable
  start of frame    checksum mark
```

**Outer frame (link layer):** `'$'`, the escaped body, `'*'`, two hex digits of checksum, optional CR LF.

**Inner packet (application layer):** `OP TYPE LL VALUE`

| Field | Values |
|---|---|
| OP | `GET`, `SET`, `RSP`, `ERR`, `PING` |
| TYPE | `N` none, `I` integer, `S` string, `J` JSON |
| LL | length of VALUE, two hex digits (`00` to `C8`, at most 200 bytes) |
| VALUE | LL bytes |

Two layers, each with one job. The frame says "here is a complete, undamaged packet". The packet says "what to do".

### 2.1 Escaping

A `$` inside the value would look like the start of a new frame. So inside the body, the bytes `$ * / CR LF` are sent as `/` followed by the byte itself. After a `/`, the next byte is always data. Example from the encoder: the value `a*b` travels as `$GET S 03 a/*b*1C`.

And the payoff: **an unescaped `$` always means "a new frame starts here"**. After line noise, the receiver throws away whatever it had and starts clean at the next `$`. That is resynchronisation, and it costs nothing.

### 2.2 The checksum, by hand (do this on the whiteboard)

Rule: add up the bytes of the **inner packet** (before escaping), keep the low 8 bits, invert them.

For `GET S 04 temp` (13 characters, spaces included):

```
G   E   T   _   S   _   0   4   _   t   e   m   p
71 +69 +84 +32 +83 +32 +48 +52 +32 +116+101+109+112  = 941 = 0x3AD
low 8 bits: 0xAD = 1010 1101
inverted:          0101 0010 = 0x52
```

Frame: `$GET S 04 temp*52`. The host program in the verification log printed exactly this sum (941, 0x3AD, low byte 0xAD, inverted 0x52).

Why sum the *unescaped* bytes: the sender and the receiver then add up the same bytes, whatever escaping happened on the wire ([serial_protocol.h:10-12](../../app/proto/serial_protocol.h#L10-L12)).

---

## 3. The task that serves this door

[proto_task.c:121-153](../../app/proto/proto_task.c#L121-L153), the loop:

```c
for (;;) {
    size_t n = io_read(link, chunk, sizeof chunk);   /* returns on the first bytes or after 1 s */
    sup_checkin(sup_id);                              /* after EVERY read                         */
    for (size_t i = 0U; i < n; i++) {
        switch (proto_rx_feed(&rx, chunk[i])) {       /* byte-by-byte state machine               */
        case PROTO_RX_FRAME:    on_frame();   break;  /* decode packet, ask the registry, answer  */
        case PROTO_RX_BAD_CS:   stats.bad_cs++; ...
        ...
```

| Detail | Where | Why it matters |
|---|---|---|
| Link: `/UART1/`, 115200 8N1, receive into a circular buffer filled by the interrupt | [proto_task.c:31](../../app/proto/proto_task.c#L31), [io_board_f411.h:23-24, 66-67](../../app/io/io_board_f411.h#L23-L24) | the interrupt only stores bytes; the task does the work |
| RX timeout 1000 ms | [line 30](../../app/proto/proto_task.c#L30), set at [line 163](../../app/proto/proto_task.c#L163) | the read returns at least once a second even when nobody talks |
| **Check-in after every read** | [line 130](../../app/proto/proto_task.c#L130) | the supervisor window is 3000 ms ([line 164](../../app/proto/proto_task.c#L164)); the task can never be silent longer than one read plus one chunk of work |
| GET / SET / PING handling | [lines 56-89](../../app/proto/proto_task.c#L56-L89) | `GET key` → `registry_get`; `SET key value` → split at the first space → `registry_set`; `GET` with no value or `GET help` → the key list |
| Answers to answers are not answered | [lines 111-113](../../app/proto/proto_task.c#L111-L113) | two gateways wired together would otherwise ping-pong forever |

**Compare with HTTP, on purpose:** the protocol task checks in after every read. The HTTP task checks in only after `accept`. That difference is the bug in note 21. Show the two loops side by side.

---

## 4. The demo

### 4.1 Wiring

A USB-to-UART adapter at **3.3 V logic** (not RS-232 levels, not 5 V):

| Adapter | NUCLEO-F411RE |
|---|---|
| RX | PA9 = USART1 TX (Arduino D8) |
| TX | PA10 = USART1 RX (Arduino D2) |
| GND | GND |

Pins from [io_board_f411.h:23-24](../../app/io/io_board_f411.h#L23-L24). Open a terminal on the adapter's port at 115200 8N1. Keep a second terminal on the ST-LINK virtual COM port (USART2): the console shows `frame ok op=GET` for every good frame ([proto_task.c:110](../../app/proto/proto_task.c#L110)) and `bad CS (rx .. calc ..)` for a bad one ([line 138](../../app/proto/proto_task.c#L138)).

### 4.2 Frames to send

Type each line and press Enter (CR LF after the checksum is allowed). Or generate any frame with `python3 tools/proto_frame.py OP TYPE VALUE`.

| Send | What it asks | Expected answer from the device |
|---|---|---|
| `$PING N 00 *C3` | are you there? (note the space before `*`: LL is `00`, then one space, then an empty value) | `$RSP S 04 pong*3F` |
| `$GET S 04 temp*52` | latest reading | `$RSP J .. {"node":1,"value":..,"timestamp":..,"seq":..}*..` (length and checksum depend on the values) |
| `$GET S 08 interval*9F` | sampling period | `$RSP J 14 {"interval_ms":2000}*..` |
| `$SET S 0D interval 5000*A2` | set the period to 5 s | `$RSP J 14 {"interval_ms":5000}*1C` |
| `$GET S 06 status*62` | counters, link, heap | `$RSP J .. {...}*..` |
| `$GET S 07 version*FF` | versions | `$RSP J .. {"fw":"0.1.0",...}*..` |
| `$GET N 00 *11` | list of keys | `$RSP J .. {"keys":[...]}*..` |
| `$GET S 04 nope*56` | unknown key | `$ERR J 24 {"error":"unknown key","key":"nope"}*C0` |
| `$SET S 0B interval 50*04` | below the 100 ms minimum | `$ERR J 26 {"error":"bad value","key":"interval"}*20` |
| `$SET S 07 temp 30*C0` | `temp` has no setter | `$ERR J 22 {"error":"read-only","key":"temp"}*AC` |
| `$SET S 0D log net debug*1C` | debug logging for the network module only | `$RSP J .. {"log":{...}}*..` |
| `$GET S 04 temp*53` | wrong checksum on purpose | no answer; the console logs `bad CS (rx 53 calc 52)` |

The `RSP` and `ERR` frames with exact checksums are what the encoder produces for those values. Answers marked `..` depend on live data.

### 4.3 The point to make while the frames scroll

Now run `curl http://192.168.1.50/interval` on the PC. It shows `{"interval_ms":5000}`, the value just set over serial. **Two doors, one house.** That one moment is the whole session.

---

## 5. Questions to ask mentees (with answers)

1. **Why does the checksum cover the unescaped bytes?**
   So sender and receiver add the same bytes, whatever escaping was applied on the wire.
2. **Noise corrupts a byte in the middle of a frame. What happens to the next frame?**
   The bad frame fails its checksum (or overflows) and is dropped. The next unescaped `$` starts a new frame, so the next frame is received normally.
3. **Why is `LL` there when the frame already has an end marker?**
   It checks the packet layer independently of the frame layer: a frame can be intact while the packet inside is malformed (`PROTO_ERR_LEN`).
4. **Why does the task check in after every `io_read`, even when no byte arrived?**
   The read returns at least every second. Checking in there proves the loop is turning, and it bounds the silence the supervisor can see.

---

## 6. Homework

1. Compute the checksum of `SET S 0D interval 5000` by hand and check it against `*A2`.
2. Send `$GET S 03 a/*b*1C` and explain the answer (`unknown key` for the key `a*b`: escaping worked).
3. Read `proto_rx_feed()` in [serial_protocol.c](../../app/proto/serial_protocol.c) and draw its state machine.
4. Read `tests/test_serial_protocol.c` (51 checks) and add one check for a frame with two escaped bytes.

---

## 7. Verification log

| Claim | How it was checked |
|---|---|
| Every request frame and every exact `RSP`/`ERR` frame in 4.2 | built on the host with `proto_build_frame()` from [serial_protocol.c](../../app/proto/serial_protocol.c) (unchanged), in the session scratchpad |
| `tools/proto_frame.py` | its output for 12 frames, including `log net debug` and the escaped `a*b`, compared with the C encoder: identical |
| Checksum arithmetic in 2.2 | printed by the same host program: sum 941 (0x3AD), low byte 0xAD, inverted 0x52 |
| Error texts (`unknown key`, `bad value`, `read-only`) | [registry.c:11-26](../../app/registry/registry.c#L11-L26), and the error JSON format at [registry.c:67-78](../../app/registry/registry.c#L67-L78) |
| Not done | not sent to a board in this session |
