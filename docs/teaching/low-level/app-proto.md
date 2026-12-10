# Low-Level Code Decode: `app/proto/` (Framed Serial Link & Protocol Task)

**Files covered:** [serial_protocol.h](../../../app/proto/serial_protocol.h), [serial_protocol.c](../../../app/proto/serial_protocol.c), [proto_task.h](../../../app/proto/proto_task.h), [proto_task.c](../../../app/proto/proto_task.c).

---

## 1. Function Categories & Internal Flows

`app/proto/` is split cleanly into a **pure-C codec/FSM** ([serial_protocol.c](../../../app/proto/serial_protocol.c), host tested by [test_serial_protocol.c](../../../tests/test_serial_protocol.c) — 51 checks) and a **FreeRTOS task wrapper** ([proto_task.c](../../../app/proto/proto_task.c)).

### Category A — Inner Application Packet Codec (`serial_protocol.c`)
Inner packet format: `OP ' ' TYPE ' ' LL ' ' VALUE` (`PROTO_VALUE_MAX = 200`, `PROTO_INNER_MAX = 211`):
- `proto_packet_set(p, op, type, value)`: Validates `op < PROTO_OP_COUNT`, `type_valid` (`N`, `I`, `S`, `J`), and `strlen(value) <= 200`; copies `value` and NUL-terminates.
- `proto_packet_encode(p, out, size)`: Formats `"<OP> <TYPE> <2-hex-len> <VALUE>"` into raw byte buffer `out`.
- `proto_packet_decode(in, len, out)`: Parses `OP` up to first `' '`, validates `' '` delimiters around `TYPE` and 2 hex digits `LL`, verifies `len - i == ll` (`PROTO_ERR_LEN`), and NUL-terminates `out->value`.

### Category B — Outer Link Frame Codec & Checksum (`serial_protocol.c`)
Outer frame format: `'$' BODY '*' CS_HI CS_LO ['\r' '\n']` (`PROTO_FRAME_MAX = 428`):
- `proto_checksum(data, len)`: 8-bit sum over the **un-escaped** inner packet bytes, bitwise inverted (`~sum`).
- `proto_frame_encode(inner, len, out, size)`: Emits `'$'`, escapes `$`, `*`, `/`, `\r`, `\n` by prefixing `'/'` (`needs_escape`), appends `'*'`, 2 uppercase hex checksum digits, and `"\r\n"`.
- `proto_build_frame(p, out, size)`: Convenience one-shot combining `proto_packet_encode()` + `proto_frame_encode()`.

### Category C — Streaming Byte-by-Byte Frame Decoder (`serial_protocol.c`)
- `proto_rx_init(rx)` / `proto_rx_feed(rx, byte)`:
  - 5-state FSM: `RX_IDLE`, `RX_BODY`, `RX_ESC`, `RX_CS_HI`, `RX_CS_LO`.
  - **Global resync:** An unescaped `'$'` (`c == '$' && state != RX_ESC`) resets `len = 0` and enters `RX_BODY` from *any* state.
  - **`RX_ESC`:** Stores next byte literally into `body[]` and returns to `RX_BODY`.
  - **`RX_CS_HI` / `RX_CS_LO`:** Decodes 2 hex digits (upper or lower case) via `hex_val()`, computes `rx->cs_calc = proto_checksum(rx->body, rx->len)`, and returns `PROTO_RX_FRAME`, `PROTO_RX_BAD_CS`, `PROTO_RX_BAD_HEX`, or `PROTO_RX_OVERFLOW`.

### Category D — Protocol Task & Command Dispatch (`proto_task.c`)
- `proto_start()`: Opens `"/UART1/"`, sets TX timeout (`100 ms`) & RX timeout (`1000 ms`) via `io_ioctl()`, registers `"proto"` with supervisor (`3000 ms`), spawns static `proto` task (`768` words stack, priority `tskIDLE_PRIORITY + 2`).
- `proto_task()`: Loops calling `io_read(link, chunk, 32)` (returns immediately on $\ge 1$ byte or every `1000 ms` timeout), calls `sup_checkin()`, feeds every byte into `proto_rx_feed()`.
- `on_frame()` $\rightarrow$ `handle(&req, &rsp)`:
  - Decodes `rx.body`; sends `$ERR J ...` on decode failure.
  - Drops `PROTO_OP_RSP` / `PROTO_OP_ERR` silently (no reply loops).
  - `PING` $\rightarrow$ `RSP S "pong"`.
  - `GET` (empty / `"help"`) $\rightarrow$ `registry_list(..., with_help = false)`.
  - `GET <key>` $\rightarrow$ `registry_get(...)` and posts `gw_post(GW_EV_REPORT)` on `REG_OK`.
  - `SET <key> <value>` $\rightarrow$ splits `in->value` in-place at first `' '` and calls `registry_set(...)`.
  - Builds response frame with `proto_build_frame()` and transmits via `io_write(link, tx_frame, n)`.
- `proto_get_stats()`: Copies `proto_stats_t` (`frames_ok`, `bad_cs`, `bad_packet`, `overflow`).

---

## 2. Interactions with Other Modules

```mermaid
flowchart LR
    UART1["USART1 (PA9/PA10)<br/>app/io/ (/UART1/ circ buf RX, polled TX)"] <--> PT["proto_task (prio 2)"]
    PT --> SP["serial_protocol.c<br/>proto_rx_feed + encode/decode"]
    PT -- "GET / SET / list" --> REG["app/registry/registry.c"]
    PT -- "error_packet()" --> JW["app/json/json_writer.c"]
    PT -- "GW_EV_REPORT" --> SUP["app/core/supervisor.c"]
    PT -- "LOG_I / LOG_W" --> LOG["app/log/log.c"]
```

---

## 3. FreeRTOS as the Backbone

- **Task & Priority (`tskIDLE_PRIORITY + 2`):** Matches `http_task` priority (below `enc_rx`/`tcpip`/`sensor`/`app`, above background `log`/`storage`/`sup`).
- **Event-driven RX with Watchdog Heartbeat:** `io_read("/UART1/", chunk, 32)` blocks on `/UART1/`'s circular-buffer binary semaphore (given by `USART1_IRQHandler`) up to `PROTO_RX_TIMEOUT = 1000 ms`, guaranteeing `sup_checkin(sup_id)` executes well within the `3000 ms` supervisor window even when the serial cable is idle.
- **Single-owner static buffers:** `rx`, `req`, `rsp`, `tx_frame[428]`, and `handle()`'s `static char result[201]` are owned solely by `proto_task` (no locks needed).

---

## Substack Code-Level Deep-Dive Angles
- **Why two layers (`$...*CS` + `OP TYPE LL VALUE`)?** Cleanly isolates framing/resync from command semantics so `serial_protocol.c` has zero hardware dependencies and tests 250 randomized frames on PC.
- **One-line resynchronization:** Why `if (c == '$' && state != RX_ESC)` in `proto_rx_feed()` recovers instantly from noise, truncated frames, or buffer overflows.
