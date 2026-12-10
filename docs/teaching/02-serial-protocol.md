# 02 — Walkthrough: The Serial Protocol Module (`app/proto/`)

## Session Goal
Train developers on Eco-Connect's **two-layer framed serial protocol** over USART1 (`PA9` TX / `PA10` RX, 115200 8N1): how framing, byte-stuffing, checksum verification, streaming state-machine decoding, and task-level command dispatch work together—and how it shares the exact same `registry` backend as the HTTP server.

---

## 1. Files to Open During the Walkthrough

| File | Purpose | Host-Tested |
|---|---|---|
| [serial_protocol.h](../../app/proto/serial_protocol.h) / [serial_protocol.c](../../app/proto/serial_protocol.c) | Pure-C inner packet codec, outer frame codec, checksum, and streaming byte decoder (`proto_rx_feed`) | Yes (`test_serial_protocol`) |
| [proto_task.h](../../app/proto/proto_task.h) / [proto_task.c](../../app/proto/proto_task.c) | FreeRTOS task reading `/UART1/` via `app/io`, feeding `proto_rx_feed`, calling `registry`, replying | — |
| [test_serial_protocol.c](../../tests/test_serial_protocol.c) | 51 host unit test checks covering framing, escaping, checksum symmetry, resync, overflow | — |
| [12-serial-protocol.md](../steps/12-serial-protocol.md) | Historical step note with hardware verification examples | — |

---

## 2. Why Two Protocol Layers?

Point out the separation of concerns documented in [serial_protocol.h](../../app/proto/serial_protocol.h):

1. **Outer Frame (Link Layer)** — answers only: *"Where does a message start/end, and did the bytes arrive intact?"*
2. **Inner Packet (Application Layer)** — answers: *"What command is being requested, with what type, length, and payload?"*

Because the inner packet has zero knowledge of framing/USART, it can be unit-tested independently, logged cleanly, and dispatched directly to the shared GET-SET `registry`.

---

## 3. Wire Format & Inner Packet Walkthrough

### 3.1 Outer Frame Layout
```text
'$'   BODY (escaped inner packet)   '*'   CS_HI   CS_LO   '\r'   '\n'
```
- **Start of Frame (`PROTO_SOF = '$'`):** An unescaped `'$'` *always* starts a new frame, allowing instant resynchronization after line noise or a truncated packet.
- **Byte-Stuffing / Escaping (`PROTO_ESC = '/'`):** Any occurrence of `'$'`, `'*'`, `'/'`, `'\r'`, or `'\n'` inside the inner packet is transmitted as `'/'` followed by that byte itself. After `'/'`, the next byte is always treated as literal body data (never as SOF or checksum marker).
- **Checksum Marker (`PROTO_CS_MARK = '*'`):** Followed by two ASCII hex digits (`CS_HI`, `CS_LO`; decoder accepts both uppercase and lowercase).
- **Checksum Rule (`proto_checksum`):** One's complement (`~sum`) of the 8-bit sum of the **un-escaped inner packet bytes**.
  - *Crucial teaching point:* Both `proto_frame_encode()` (TX) and `proto_rx_feed()` (RX) compute `proto_checksum()` over the exact same un-escaped inner bytes. (An earlier prototype summed different slices on TX vs RX and failed!)
- **Optional `\r\n`:** Emitted on TX so frames are readable in a serial terminal; ignored (`RX_IDLE`) on RX so scripts do not have to send CRLF.

### 3.2 Inner Packet Layout
```text
OP   ' '   TYPE   ' '   LL   ' '   VALUE
```
- **`OP` (`proto_op_t`):** `GET`, `SET`, `RSP`, `ERR`, `PING`
- **`TYPE` (`proto_type_t`):** `'N'` (none), `'I'` (integer), `'S'` (string), `'J'` (JSON)
- **`LL`:** Two ASCII hex digits giving the byte length of `VALUE` (`00`..`C8`, since `PROTO_VALUE_MAX = 200U`).
- **`VALUE`:** `LL` bytes (`PROTO_INNER_MAX` = 211 bytes; worst-case all-escaped `PROTO_FRAME_MAX` = 428 bytes).

### 3.3 Concrete Wire Examples
| Direction | Meaning | Frame on the Wire |
|---|---|---|
| Client $\rightarrow$ GW | Ping | `$PING N 00 *C3\r\n` |
| GW $\rightarrow$ Client | Pong | `$RSP S 04 pong*..` |
| Client $\rightarrow$ GW | Read temperature | `$GET S 04 temp*52\r\n` |
| GW $\rightarrow$ Client | Reading JSON | `$RSP J .. {"node":1,"value":23.13,"timestamp":4004,"seq":2}*..` |
| Client $\rightarrow$ GW | Set interval | `$SET S 0D interval 5000*A2\r\n` |
| GW $\rightarrow$ Client | Error response | `$ERR J .. {"error":"unknown key","key":"..."}*..` |

*(Walk trainees through verifying `$GET S 04 temp*52`: sum of ASCII bytes of `"GET S 04 temp"` mod 256, bitwise NOT $\rightarrow$ `0x52`.)*

---

## 4. The Streaming Byte Decoder (`proto_rx_feed`)

On a microcontroller, UART bytes arrive in chunks (or one byte at a time), not neatly aligned to message boundaries. `proto_rx_t` solves this with a 5-state FSM (`serial_protocol.c`):

```mermaid
stateDiagram-v2
    [*] --> RX_IDLE
    RX_IDLE --> RX_BODY : "unescaped '$' (resets len=0)"
    RX_BODY --> RX_ESC : "'/'"
    RX_BODY --> RX_CS_HI : "'*'"
    RX_BODY --> RX_BODY : "data byte (store in body[])"
    RX_BODY --> RX_IDLE : "len >= PROTO_INNER_MAX -> PROTO_RX_OVERFLOW"
    RX_ESC --> RX_BODY : "any byte -> store literally in body[]"
    RX_CS_HI --> RX_CS_LO : "valid hex digit"
    RX_CS_HI --> RX_IDLE : "invalid hex -> PROTO_RX_BAD_HEX"
    RX_CS_LO --> RX_IDLE : "valid hex -> check CS (PROTO_RX_FRAME or PROTO_RX_BAD_CS)"
    RX_CS_LO --> RX_IDLE : "invalid hex -> PROTO_RX_BAD_HEX"
    RX_ESC --> RX_BODY : "Wait: escaped '$' is data, NOT SOF!"
```

Key lines to highlight in `serial_protocol.c`:
- **Line 227 (Global resync):** `if (c == (uint8_t)PROTO_SOF && rx->state != RX_ESC)` restarts the frame from *any* state (even mid-checksum or mid-body of a truncated frame), **unless** we are right after `'/'` (`RX_ESC`), in which case `'$'` is payload data.
- **Lines 269–271:** Stores `rx->cs_rx` and `rx->cs_calc` inside `proto_rx_t` so `proto_task` can log exact diagnostics: `bad CS (rx 00 calc 52)`.

---

## 5. Task Runtime Flow (`app/proto/proto_task.c`)

Walk through `proto_start()` and `proto_task()`:

1. **Opening the Link via `app/io/`:**
   - `proto_start()` calls `io_open("/UART1/", 0U)` (board defaults: 115200 8N1, **512 B RX circular buffer**, **polled TX**).
   - Configures timeouts via `io_ioctl`: `PROTO_TX_TIMEOUT = 100 ms`, `PROTO_RX_TIMEOUT = 1000 ms`.
   - Registers with supervisor (`sup_register("proto", 3000U)`) and starts static task `proto` at priority `tskIDLE_PRIORITY + 2` with `768` words stack.
2. **Receive & Supervisor Loop (`proto_task`):**
   - Calls `io_read(link, chunk, 32)`. Because `/UART1/` RX is in circular-buffer mode, `io_read` returns **immediately as soon as $\ge 1$ byte arrives**, or after `1000 ms` timeout so `sup_checkin(sup_id)` keeps the supervisor happy even on an idle link.
   - Feeds each byte into `proto_rx_feed(&rx, chunk[i])`, tracking `frames_ok`, `bad_cs`, `overflow` in `proto_stats_t`.
3. **Command Dispatch (`on_frame` $\rightarrow$ `handle`):**
   - Decodes `rx.body` via `proto_packet_decode()`. On error, replies with `$ERR J ...`.
   - Ignores `PROTO_OP_RSP` and `PROTO_OP_ERR` (never reply to a peer's reply—prevents reply loops!).
   - `PING` $\rightarrow$ `RSP S "pong"`.
   - `GET` (empty or `"help"`) $\rightarrow$ `registry_list(result, sizeof result, false)` (omits help text so it fits within `PROTO_VALUE_MAX = 200` bytes).
   - `GET <key>` $\rightarrow$ `registry_get(in->value, ...)`.
   - `SET <key> <value>` $\rightarrow$ splits at first `' '` in-place and calls `registry_set(...)`.
   - If `GET` succeeds, posts `gw_post(GW_EV_REPORT)` to the gateway state machine.
   - Encodes response via `proto_build_frame()` and sends with `io_write(link, tx_frame, n)`.

---

## 6. Host Test Demo & Discussion Questions

Run `make test` and walk through [test_serial_protocol.c](../../tests/test_serial_protocol.c) (51 checks):
- `frame_escaping` — sends `"a$b*c/d\r\ne"`, asserts there is **only one** unescaped `'$'` in the frame, and verifies round-trip decode.
- `checksum_symmetry` — loops over all 5 opcodes $\times$ 50 payloads containing `$*/` to prove TX and RX checksums always agree.
- `rx_resync_and_noise` — feeds `"noise\r\n"` + truncated `"$GET S 08 inter"` + valid `PING` + valid `GET temp`, verifying both valid frames are recovered.
- `rx_overflow` — overflows `PROTO_INNER_MAX` and proves the next `'$'` immediately recovers.

**Discussion / Exercise for Trainees:**
- Why is `PROTO_RX_TIMEOUT` set to `1000 ms` when the supervisor deadline for `"proto"` is `3000 ms`? *(So the task wakes at least once per second to call `sup_checkin` even if nothing arrives on USART1.)*
- Why does `GET` on serial pass `with_help = false` to `registry_list()`, while `PROTO_VALUE_MAX` is 200? *(To keep `PROTO_FRAME_MAX` bounded at 428 bytes and fit all key names inside a single 200-byte packet.)*
