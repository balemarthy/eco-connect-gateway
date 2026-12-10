# Low-Level Code Decode: `app/json/` (Heap-Free JSON Engine)

**Files covered:** [json_writer.h](../../../app/json/json_writer.h), [json_writer.c](../../../app/json/json_writer.c), [json_parser.h](../../../app/json/json_parser.h), [json_parser.c](../../../app/json/json_parser.c), [json_reading.h](../../../app/json/json_reading.h), [json_reading.c](../../../app/json/json_reading.c).

---

## 1. Function Categories & Internal Flows

**Pure C module:** Zero `#include` of FreeRTOS, lwIP, or STM32 HAL headers. Compiles identically for Cortex-M4F and host `gcc` ([test_json.c](../../../tests/test_json.c), 73 checks).

### Category A — Streaming Writer (`json_writer.h` / `.c`)
1. **Lifecycle & Safety:**
   - `jw_init(w, buf, size)`: Resets `len = 0`, `depth = 0`, `need_comma = 0`, `after_key = false`, sets `overflow = (buf == NULL || size == 0U)`, and NUL-terminates `buf[0] = '\0'`.
   - `put_char(w, c)` (static): Checks `w->overflow`, then `if (w->len + 1U >= w->size)` (always reserves 1 byte for `'\0'`). On overflow, sets sticky `w->overflow = true` so all later calls become no-ops.
   - `jw_ok(w)` / `jw_finish(w)`: Returns `0` if `overflow || depth != 0U || after_key`; otherwise returns `w->len`.
2. **Container & Comma State Machine:**
   - `jw_object_begin/end`, `jw_array_begin/end`: Implemented via `open_container` / `close_container` (`JW_MAX_DEPTH = 8U`).
   - `before_value(w)`: If `after_key` is set, clears it without emitting `,`. Otherwise inspects bit `1U << w->depth` in `uint8_t need_comma`; emits `,` if set, then sets the bit. `open_container()` emits `'{'` or `'['`, increments `w->depth++`, and clears `1U << w->depth` so the inner container starts comma-free.
   - `jw_key(w, key)`: Calls `before_value`, escapes key, emits `':'`, sets `after_key = true`.
3. **Scalar & Convenience Emitters:**
   - `jw_str` (`put_escaped`: escapes `"`, `\`, `\n`, `\r`, `\t`, and `< 0x20` as `\u00XX`), `jw_uint`, `jw_int` (handles `INT32_MIN` safely via `-(int64_t)v`), `jw_fixed2` (`centi` $\rightarrow$ integer `.` 2 digits, e.g., `-5` $\rightarrow$ `"-0.05"`), `jw_bool`, `jw_null`, `jw_raw` (unquoted pre-formatted JSON).
   - Shortcuts: `jw_kv_str`, `jw_kv_int`, `jw_kv_uint`, `jw_kv_fixed2`, `jw_kv_bool`.

### Category B — Reading Serializer (`json_reading.h` / `.c`)
- `json_reading_members(w, r)`: Emits `"node"`, `"value"` (`jw_fixed2`), `"timestamp"`, `"seq"`, plus `"status":"sensor_error"` if `r->status != READING_OK`.
- `json_reading_put(w, r)`: Wraps `json_reading_members` in `{ ... }`.
- `json_reading_write(buf, size, r)`: One-shot `jw_init` + `json_reading_put` + `jw_finish` into a buffer sized `JSON_READING_MAX` (`112U`, verified against worst-case 99-char + NUL reading).

### Category C — Zero-Copy Flat Object Parser (`json_parser.h` / `.c`)
1. **Scanner & Grammar Validation:**
   - `json_parse_object(text, len, out)`: Operates on explicit `(text, len)` slice (does **not** require NUL-termination; allows trailing whitespace and trailing `'\0'` from fixed buffers).
   - `scan_string`: Scans `"..."`, rejects raw control chars `< 0x20`, validates `\uXXXX` hex digits and standard escapes (`\"`, `\\`, `\/`, `\b`, `\f`, `\n`, `\r`, `\t`), returns zero-copy slice `{ ptr, uint16_t len }`.
   - `scan_number`: Enforces RFC 8259 number syntax (`-?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?`).
   - `scan_literal`: Matches `"true"`, `"false"`, `"null"`.
   - Rejects nested `{` / `[` (`JSON_ERR_NESTED`), duplicate keys (`JSON_ERR_DUPLICATE`), and $> 8$ members (`JSON_ERR_TOO_MANY`).
2. **Lookup & Typed Extraction:**
   - `json_find(obj, key)`: Linear scan comparing `key_len` + `memcmp`.
   - `json_get_int(obj, key, &out)`: Ensures `JSON_T_NUMBER`, rejects `.` or `e`/`E` (`JSON_ERR_TYPE`), checks `INT32_MIN..INT32_MAX` (`JSON_ERR_RANGE`).
   - `json_get_bool(obj, key, &out)`: Ensures `JSON_T_BOOL`.
   - `json_get_string(obj, key, buf, size)`: Unescapes into caller buffer (`\u00XX` $< 0x80$ $\rightarrow$ ASCII, $\ge 0x80$ $\rightarrow$ `'?'`), checks `size` (`JSON_ERR_RANGE`).
   - `json_status_str(st)`: Human-readable error text used in HTTP/serial error payloads.

---

## 2. Interactions with Other Modules

```mermaid
flowchart LR
    APP["app_task.c"] -- "json_reading_write()" --> JW["json_writer / json_reading"]
    STO["storage_task.c"] -- "json_reading_write() -> READINGS.LOG\njson_reading_put() -> GET /log array" --> JW
    MQTT["mqtt_demo.c"] -- "json_reading_write() -> MQTT payload" --> JW
    REG["registry.c & commands.c"] -- "jw_* -> JSON for every GET/SET key" --> JW
    PROTO["proto_task.c"] -- "jw_* -> ERR J error JSON" --> JW
    HTTP["http_router.c"] -- "jw_* -> HTTP JSON error responses" --> JW
    HTTP -- "json_parse_object() + json_get_int/string()\n(POST /interval, POST /ota)" --> JP["json_parser"]
```

---

## 3. FreeRTOS as the Backbone

- **Task-context independence:** `app/json/` allocates **0 bytes of heap** and creates **0 FreeRTOS primitives**—it is reentrant across tasks as long as each caller passes its own stack/static `json_writer_t` or `json_object_t` and output buffer.
- **Stack discipline on RTOS tasks:**
  - `app_task`, `storage_task`, and `mqtt_task` allocate `char json[JSON_READING_MAX]` (112 B) on stack or static storage.
  - `http_task` parses directly out of its static `req_buf[HTTP_REQUEST_MAX]` (zero-copy `json_object_t` on stack) and writes straight into static `body_buf[1536]`.
  - `commands.c` / `registry.c` executes getters/setters inside whichever client task called it (`http` or `proto`), relying on `app_latest()` or `storage_task`'s `get_history()` critical sections to grab thread-safe snapshots before serializing.

---

## Substack Code-Level Deep-Dive Angles
- **8-bit comma bitmask (`need_comma`) + sticky `overflow`:** Two 1-byte booleans/bitmasks eliminate dynamic arrays and prevent half-written JSON from ever leaving the gateway.
- **Zero-copy parsing on slices (`text, len`):** Why `json_parse_object()` works without NUL-termination so HTTP bodies inside `req_buf` need zero string copying before parsing.
- **Fixed-point `jw_fixed2` (`INT32_MIN` trap):** Why `-(int64_t)centi` avoids undefined behavior in C when formatting `-2147483648` without pulling in `float` `snprintf`.
