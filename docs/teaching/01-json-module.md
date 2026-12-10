# 01 — Walkthrough: The JSON Module (`app/json/`)

## Session Goal
Train developers on how Eco-Connect generates and parses JSON **without heap allocation (`malloc`/`realloc`)**, without `printf`/`float` formatting overhead, and with strict overflow and syntax safety—plus how host tests verify every edge case in milliseconds.

---

## 1. Files to Open During the Walkthrough

| File | Purpose | Host-Tested |
|---|---|---|
| [json_writer.h](../../app/json/json_writer.h) / [json_writer.c](../../app/json/json_writer.c) | Stateful streaming JSON serializer into a caller-owned `char[]` buffer | Yes (`test_json`) |
| [json_parser.h](../../app/json/json_parser.h) / [json_parser.c](../../app/json/json_parser.c) | Zero-copy flat JSON object parser + typed getters | Yes (`test_json`) |
| [json_reading.h](../../app/json/json_reading.h) / [json_reading.c](../../app/json/json_reading.c) | Domain helper: `reading_t` $\rightarrow$ JSON object | Yes (`test_json`) |
| [test_json.c](../../tests/test_json.c) | 73 host unit test checks covering writer, reading, and parser | — |
| [11-json.md](../steps/11-json.md) | Historical step note explaining design decisions | — |

---

## 2. Why Custom Heap-Free JSON?

In embedded systems with 128 KB RAM (and 39 KB headroom after lwIP, FreeRTOS, and FatFs):
- An earlier prototype used `malloc`/`realloc` per JSON key, risking heap fragmentation and out-of-memory failures at runtime.
- `snprintf(..., "%.2f", ...)` pulls in heavy floating-point `printf` code and increases stack usage.
- A streaming writer + flat zero-copy parser keeps **RAM 100% deterministic**, stays **pure C** (no RTOS/HAL headers), and prevents truncated/half-formed JSON from ever appearing on the wire.

---

## 3. Deep Dive: `json_writer` (`app/json/json_writer.h`, `.c`)

### 3.1 The `json_writer_t` State Struct

```c
typedef struct {
    char    *buf;
    size_t   size;
    size_t   len;
    bool     overflow;
    uint8_t  depth;
    uint8_t  need_comma;      /* bit n: depth n already holds a value */
    bool     after_key;       /* a key was written, the value comes next (no comma) */
} json_writer_t;
```

Walk trainees through the 3 clever mechanics inside `json_writer.c`:

1. **Sticky Overflow + Always NUL-Terminated (`put_char`)**
   - `put_char()` checks `if (w->overflow) return;` first, then checks `if (w->len + 1U >= w->size)` (reserving 1 byte for `'\0'`).
   - Once `overflow` becomes `true`, every subsequent write is silently ignored and `buf` remains valid NUL-terminated C string up to `size - 1` chars.
   - `jw_finish(w)` returns `0` if `w->overflow || w->depth != 0U || w->after_key`. Callers simply check `if (jw_finish(&w) > 0U)`—so a short buffer or unclosed `{` / `[` can **never** emit half a JSON document!

2. **Automatic Comma Placement (`need_comma` bitmask + `after_key`)**
   - Maximum nesting depth is `JW_MAX_DEPTH` (`8U`), so `need_comma` fits in a single `uint8_t` bitmask (bit `n` tracks whether depth `n` has already emitted a value).
   - `before_value(w)`:
     - If `w->after_key` is `true` (we just emitted `"key":`), clear `after_key` and do **not** emit a comma.
     - Otherwise, check bit `1U << w->depth` in `need_comma`: if set, emit `','`; then set that bit.
   - `open_container()` calls `before_value()`, emits `'{'` or `'['`, increments `depth`, and clears the bit for the *new* depth (`w->need_comma &= ~(1U << w->depth)`).

3. **Fixed-Point Temperature Formatting without Floats (`jw_fixed2`)**
   - `reading_t.value_centi` stores temperature in $0.01\,^\circ\text{C}$ (e.g., `2510` = `25.10`).
   - `jw_fixed2(w, centi)` handles negative values safely including `INT32_MIN` (`(uint32_t)(-(int64_t)centi)`), emits `'-'` if negative, then prints `a / 100U`, `'.'`, `(a % 100U) / 10U`, and `a % 10U`.
   - Example: `-5` $\rightarrow$ `"-0.05"`, `2510` $\rightarrow$ `"25.10"`.

4. **String Escaping (`put_escaped`) & Raw Injection (`jw_raw`)**
   - Escapes `"`, `\`, `\n`, `\r`, `\t`, and any control character `< 0x20` as `\u00XX`.
   - `jw_raw(w, json)` inserts pre-formatted valid JSON (used when embedding stored records or sub-objects).

---

## 4. Deep Dive: `json_reading` (`app/json/json_reading.h`, `.c`)

Look at the three-layer helper design:
- `json_reading_members(w, r)` — writes `"node"`, `"value"`, `"timestamp"`, `"seq"` (and `"status":"sensor_error"` when `r->status != READING_OK`) into an *already open* `{...}` object. Used by `commands.c` for `GET temp`.
- `json_reading_put(w, r)` — wraps `json_reading_members` in `jw_object_begin`/`jw_object_end`. Used by `storage_task.c` inside a JSON `"records":[...]` array.
- `json_reading_write(buf, size, r)` — standalone one-shot serializer into a `char buf[JSON_READING_MAX]`.

**Teaching moment (`JSON_READING_MAX = 112U`):**
Show trainees line 19 of `json_reading.h` and `docs/steps/11-json.md`: the first guess for `JSON_READING_MAX` was 96 bytes, and host unit test `reading_json()` in `test_json.c` (testing `UINT32_MAX`, `INT32_MIN`, and `"status":"sensor_error"`, totaling 99 chars + NUL) proved 96 was too small—so it was raised to `112U`.

---

## 5. Deep Dive: `json_parser` (`app/json/json_parser.h`, `.c`)

The parser is intentionally scoped to **flat JSON objects** (used for config and commands like `{"interval_ms":2000}` or `{"cmd":"set","key":"log","value":"debug"}`).

### 5.1 Zero-Copy Design
- `json_parse_object(const char *text, size_t len, json_object_t *out)` takes an explicit `(text, len)` slice—**it does not require `text` to be NUL-terminated** (critical for HTTP request bodies inside a larger receive buffer, verified by `parser_not_nul_terminated()`).
- `json_object_t` holds up to `JSON_MAX_PAIRS` (`8U`) `json_pair_t` entries.
- Each `json_pair_t` stores `{ key, key_len, val, val_len, type }` pointing **directly into the caller's `text` buffer** (zero copies during parsing).

### 5.2 Strict Validation Rules (No Guessing)
Walk through `json_parse_object()` and show what fails with explicit `json_status_t` codes:
- **Nested objects/arrays (`{` or `[` as a value):** rejected with `JSON_ERR_NESTED`.
- **Duplicate keys:** checked on insert against `out->pair[0..count-1]` $\rightarrow$ `JSON_ERR_DUPLICATE`.
- **More than 8 members:** `JSON_ERR_TOO_MANY`.
- **Strings (`scan_string`):** rejects raw control chars (`< 0x20`), validates escapes (`\"`, `\\`, `\/`, `\b`, `\f`, `\n`, `\r`, `\t`, and `\uXXXX` with 4 hex digits).
- **Numbers (`scan_number`):** RFC 8259 grammar `-?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?` (rejects leading zeros like `01`, trailing dots like `1.`, or bare `-`).
- **Trailing data:** only whitespace (and trailing `'\0'` from fixed buffers) allowed after `}`.

### 5.3 Typed Getters
- `json_get_int(obj, key, &out)`: verifies `JSON_T_NUMBER`, rejects fractions/exponents (`JSON_ERR_TYPE`), and checks `INT32_MIN..INT32_MAX` (`JSON_ERR_RANGE`).
- `json_get_bool(obj, key, &out)`: verifies `JSON_T_BOOL`.
- `json_get_string(obj, key, buf, size)`: unescapes string into caller's `buf` (converting `\uXXXX` < `0x80` to ASCII, `>= 0x80` to `'?'`) and checks buffer fit (`JSON_ERR_RANGE`).

---

## 6. Where JSON Is Used Across the Gateway

Show trainees these call sites so they see the module in action:
1. **HTTP Server (`POST /interval`, `POST /ota`, error JSON):** [http_router.c](../../app/http/http_router.c) parses request bodies with `json_parse_object` + `json_get_int`/`json_get_string`, and formats JSON error bodies with `jw_*`.
2. **GET-SET Registry & Commands:** [registry.c](../../app/registry/registry.c) wraps every getter (`temp`, `interval`, `node`, `log`, `status`, `version`, `history`) in `{ ... }` and produces `{"error":"...","key":"..."}` on failures.
3. **Serial Protocol Task:** [proto_task.c](../../app/proto/proto_task.c) builds `$ERR J ...` error frames using `jw_*`.
4. **App & Storage & MQTT Tasks:** [app_task.c](../../app/core/app_task.c), [storage_task.c](../../app/storage/storage_task.c), and [mqtt_demo.c](../../app/mqtt/mqtt_demo.c) format readings as JSON via `json_reading_write` / `json_reading_put`.

---

## 7. Host Test Demo & Discussion Questions

Run `make test` and inspect the `test_json` section (14 test functions, 73 checks):
- `writer_overflow` — shows buffer remains 7 chars + NUL (`"{\"key\":"`) and `jw_finish()` returns `0`.
- `parser_not_nul_terminated` — shows parsing `{"interval_ms":500}GARBAGE` with `len = 19`.

**Discussion / Exercise for Trainees:**
- Why does `json_parse_object` reject `{"a":1,"a":2}` (`JSON_ERR_DUPLICATE`) instead of overwriting? *(Prevents ambiguous command payloads.)*
- Look at `json_get_string` line 338: non-ASCII `\uXXXX` becomes `'?'`. What would need to change to support UTF-8? *(Refer to the mentee note in [11-json.md](../steps/11-json.md).)*
