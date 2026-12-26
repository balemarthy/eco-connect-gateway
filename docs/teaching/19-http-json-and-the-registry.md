# 19 — HTTP and JSON, and How the Registry Joins Them to the App

| | |
|---|---|
| Owner | Vamsi |
| Logged | 2026-12-26 |
| Scope | `app/http/`, `app/json/`, `app/registry/`, and the getters and setters in `app/registry/commands.c` |
| Reader | someone who knows C, has seen a browser, and has never written a server |
| Verified at | commit `c519987`; every HTTP request and response below was produced by running this repo's own router code on the host (verification log at the end) |
| Status | ready to teach; nothing was run on the board in this session |

Session guide: [17-session-guide-bsp-http-json-proto.md](17-session-guide-bsp-http-json-proto.md). Deeper dives already in the repo: [01-json-module.md](01-json-module.md), [low-level/app-json.md](low-level/app-json.md), [low-level/app-registry.md](low-level/app-registry.md).

---

## 0. The one idea to leave the room with

**HTTP and the serial protocol are two front doors into the same house. The house is the registry. JSON is the language spoken inside.**

```mermaid
flowchart LR
    PC["PC: browser / curl"] -->|"Ethernet, TCP :80"| HTTP["app/http/<br/>parse request, route"]
    TERM["PC: serial terminal"] -->|"USART1, 115200"| PROTO["app/proto/<br/>frame, packet"]
    HTTP -->|"registry_get / registry_set"| REG["app/registry/<br/>key -> getter / setter"]
    PROTO -->|"registry_get / registry_set"| REG
    REG -->|"getter"| OWNERS["owners of the values:<br/>app task (latest reading),<br/>sensor (interval, node), log,<br/>storage (history), ..."]
    REG -.->|"JSON out (json_writer)"| HTTP
    REG -.->|"JSON out (json_writer)"| PROTO
    HTTP -.->|"JSON in (json_parser): POST body"| HTTP
```

What follows from that one picture:
- A command behaves the same on both doors: the same validation, the same answer, the same error text. The header says so in its first paragraph ([registry.h:4-7](../../app/registry/registry.h#L4-L7)).
- Adding a new value to the product means **one registry entry**, and both doors can read it.
- HTTP and the serial protocol never call the sensor or the app task directly. They only know keys.

The order to teach: JSON (the language), then the registry (the house), then HTTP (the first door). The serial protocol (the second door) is note 20.

---

## 1. JSON in five minutes

JSON is text that describes data. An **object** is `{ }` with `"key": value` pairs separated by commas. Values are strings, numbers, `true`, `false`, `null`, objects, or arrays `[ ]`.

```json
{"node":1,"value":25.10,"timestamp":24000,"seq":12}
```

Why JSON on a microcontroller, when bytes would be smaller: a browser shows it, `curl` prints it, every language on the PC side parses it, and a human can read it in a log. Costs: more bytes and text parsing. On a 115200-baud link and a LAN, the bytes do not matter.

This repo has two halves, both **pure C** (no RTOS, no HAL, no `malloc`), so both run in host tests.

### 1.1 The writer (JSON out): [json_writer.h](../../app/json/json_writer.h)

```c
char buf[96];
json_writer_t w;
jw_init(&w, buf, sizeof buf);       /* caller owns the buffer        */
jw_object_begin(&w);                /* {                             */
jw_kv_int(&w, "node", 1);           /* "node":1                      */
jw_kv_fixed2(&w, "value", 2510);    /* ,"value":25.10   (comma added) */
jw_object_end(&w);                  /* }                             */
size_t n = jw_finish(&w);           /* length, or 0 if it did not fit */
```

Four design points, each one a teaching moment:

| Point | Where | Why |
|---|---|---|
| **No heap.** The caller passes the buffer. | [json_writer.h:4-11](../../app/json/json_writer.h#L4-L11) | The size is known at compile time; nothing can fail at run time because of fragmentation. |
| **Commas are automatic.** One bit per nesting level remembers "this level already holds a value". | `need_comma` in the struct, [line 31](../../app/json/json_writer.h#L31); depth up to 8 ([line 23](../../app/json/json_writer.h#L23)) | The caller cannot forget or double a comma. |
| **Overflow is sticky and safe.** After the first overflow every later call is ignored, the buffer stays NUL-terminated, and `jw_finish()` returns 0. | [json_writer.h:13-14](../../app/json/json_writer.h#L13-L14) | Callers check once, at the end, not after every call. |
| **Fixed-point numbers.** `jw_fixed2(w, 2510)` prints `25.10`; `-5` prints `-0.05`. | [line 48](../../app/json/json_writer.h#L48) | The temperature travels as an integer in hundredths of a degree ([readings.h:20](../../app/core/readings.h#L20)). No `float` formatting is needed; newlib-nano's `printf` leaves `%f` out unless it is linked in on purpose (`-u _printf_float`). |

The reading has its own small encoder, [json_reading.c](../../app/json/json_reading.c):

```c
void json_reading_members(json_writer_t *w, const reading_t *r)
{
    jw_kv_uint(w, "node", r->node);
    jw_kv_fixed2(w, "value", r->value_centi);
    jw_kv_uint(w, "timestamp", r->timestamp_ms);
    jw_kv_uint(w, "seq", r->seq);
    if (r->status != READING_OK) {
        jw_kv_str(w, "status", "sensor_error");
    }
}
```

Note the name: **members**. It writes the pairs only, not the braces. Section 2 shows why.

### 1.2 The parser (JSON in): [json_parser.h](../../app/json/json_parser.h)

```c
json_object_t obj;                                   /* up to 8 pairs, on the stack */
if (json_parse_object(body, body_len, &obj) == JSON_OK) {
    int32_t ms;
    if (json_get_int(&obj, "interval_ms", &ms) == JSON_OK) { ... }
}
```

| Point | Where | Why |
|---|---|---|
| **Flat objects only.** A nested object or array is rejected with `JSON_ERR_NESTED`. | [json_parser.h:1-8](../../app/json/json_parser.h#L1-L8), [line 22](../../app/json/json_parser.h#L22) | Commands are flat: `{"interval_ms":5000}`. Refusing nesting keeps the parser small and its memory fixed. |
| **Zero copy.** Each pair is two pointers into the input text plus lengths. | `json_pair_t`, [lines 37-43](../../app/json/json_parser.h#L37-L43) | No string buffers. The input must stay alive while you use the result. |
| **At most 8 pairs, no duplicate keys.** | [lines 17, 27](../../app/json/json_parser.h#L17) | `{"a":1,"a":2}` is ambiguous; rejecting it is safer than picking one. |
| **Typed getters.** `json_get_int` refuses a string `"5000"` (`JSON_ERR_TYPE`). | [lines 53-56](../../app/json/json_parser.h#L53-L56) | The error says exactly what was wrong (section 5). |

---

## 2. The registry: the house both doors open into

### 2.1 What it is

A static table of up to 16 entries ([registry.h:26](../../app/registry/registry.h#L26)). Each entry is:

```c
typedef struct {
    const char *key;     /* "interval"                           */
    const char *help;    /* "sampling period in ms"              */
    reg_get_fn  get;     /* writes JSON members; NULL = write-only */
    reg_set_fn  set;     /* takes the value AS TEXT; NULL = read-only */
    void       *ctx;
} reg_entry_t;
```

([registry.h:45-51](../../app/registry/registry.h#L45-L51)). It is filled once at start-up, before the scheduler, and only read afterwards ([registry.h:4](../../app/registry/registry.h#L4)). Because nobody writes the table after boot, two tasks (HTTP and proto) can search it at the same time without a lock.

### 2.2 The two rules of the contract

**Rule 1: a getter writes members into an open writer; the registry adds the braces.** [run_get, registry.c:86-100](../../app/registry/registry.c#L86-L100):

```c
jw_init(&w, out, size);
jw_object_begin(&w);                    /* registry writes {   */
reg_status_t st = e->get(&w, e->ctx);   /* getter writes pairs */
if (st != REG_OK) {
    return fail(st, e->key, out, size); /* replace with an error object */
}
jw_object_end(&w);                      /* registry writes }   */
if (jw_finish(&w) == 0U) {
    return fail(REG_ERR_SPACE, e->key, out, size);
}
```

So every answer is a complete JSON object, every error is a complete JSON object, and no getter can forget a brace. This is why `json_reading_members()` writes members only: it can be dropped into the `temp` getter, or into a bigger object elsewhere.

**Rule 2: a setter receives text.** `registry_set("interval", "5000", ...)`. Text, because the serial protocol receives text (`SET interval 5000`), and HTTP can easily produce text from JSON. One setter, one validation rule, two doors.

After a successful set, the registry answers with the **new value** by running the getter ([registry.c:138](../../app/registry/registry.c#L138)). A client that sets the interval sees what the device actually holds now.

### 2.3 Who registers what

[commands.c:164-171](../../app/registry/commands.c#L164-L171), registered by `commands_init()` from `main()`:

| Key | Get | Set | Getter reads from | Example answer |
|---|---|---|---|---|
| `temp` | yes | no | `app_latest()`, the last reading (critical section, [app_task.c:85-95](../../app/core/app_task.c#L85-L95)) | `{"node":1,"value":25.10,"timestamp":24000,"seq":12}` |
| `interval` | yes | yes, 100..60000 ms | `sensor_get_interval_ms()` | `{"interval_ms":2000}` |
| `node` | yes | yes, 1..65535 | `sensor_get_node_id()` | `{"node":1}` |
| `log` | yes | yes (`debug`, or `net debug`) | log levels | `{"log":{"default":"info"}}` |
| `status` | yes | no | uptime, counters, state, link, IP, heap | |
| `version` | yes | no | `FW_VERSION`, FreeRTOS, lwIP versions | |

Other modules register their own keys when they start: `history` (storage, [storage_task.c:97-99](../../app/storage/storage_task.c#L97-L99)), `mqtt` (MQTT demo), `ota` and `ota_url` (OTA demo).

**Thread safety lives with the owner, not in the registry.** The comment at [commands.c:1-4](../../app/registry/commands.c#L1-L4): "Each entry calls the thread-safe API of the module that owns the value." Example: `app_latest()` copies the reading inside a critical section; `sensor_set_interval_ms()` range-checks and changes the FreeRTOS timer period ([sensor_task.c:181-191](../../app/sensor/sensor_task.c#L181-L191)).

### 2.4 A naming trap to show mentees

- HTTP `GET /log` reads registry key **`history`** (the stored readings), [http_router.c:234-238](../../app/http/http_router.c#L234-L238).
- Serial `GET log` reads registry key **`log`** (the log levels).

Same word, two different things. It works, but a mentee will trip over it. Good discussion question: rename one of them, or document it in both places?

---

## 3. HTTP in five minutes

HTTP/1.1 is text over a TCP connection. The client sends a request; the server sends one response.

```
POST /interval HTTP/1.1            <- request line: METHOD SP PATH SP VERSION CRLF
Host: 192.168.1.50                 <- headers, one per line
Content-Type: application/json
Content-Length: 20                 <- how many body bytes follow the blank line
                                   <- blank line (CRLF CRLF ends the headers)
{"interval_ms":5000}               <- body, exactly 20 bytes
```

```
HTTP/1.1 200 OK                    <- status line
Content-Type: application/json
Content-Length: 20
Cache-Control: no-store
Connection: close                  <- "after this response I close the connection"
                                   <- blank line
{"interval_ms":5000}
```

Three things the server must know: where the headers end (the first `\r\n\r\n`), how long the body is (`Content-Length`), and when to stop waiting for a client that sends too little (a timeout; this is where note 21's bug lives).

### 3.1 The pieces, and which ones are pure C

| File | Job | Pure C, host-tested? |
|---|---|---|
| [http_server.c](../../app/http/http_server.c) | the task: listen on :80, accept, read bytes with lwIP `netconn`, call the router, write, close | **no**, needs lwIP and FreeRTOS |
| [http_router.c](../../app/http/http_router.c) | `http_parse_request()` (text → struct) and `http_route()` (struct → response) | yes, `tests/test_http.c`, 82 checks |
| [http_response.c](../../app/http/http_response.c) | status line and headers, body helpers with HTML escaping | yes (same test) |

The split is the design lesson: **everything that can be tested on a PC is kept away from the network code.** The one file that is not host-tested is the one where the bug in note 21 sits. That is no coincidence, and it makes a good discussion point.

### 3.2 The routes

[http_router.c:351-361](../../app/http/http_router.c#L351-L361):

```c
static const route_t routes[] = {
    { "/",         h_root,         NULL,            "GET" },
    { "/temp",     h_temp,         NULL,            "GET" },
    { "/interval", h_interval_get, h_interval_post, "GET, POST" },
    { "/status",   h_status,       NULL,            "GET" },
    { "/version",  h_version,      NULL,            "GET" },
    { "/log",      h_log,          NULL,            "GET" },
    /* "/ota" with GET and POST when built with DEMO=ota */
};
```

One row per path, one handler per method. A `NULL` handler means "this method is not allowed here", answered with 405 and an `Allow:` header that lists what is ([lines 376-381](../../app/http/http_router.c#L376-L381)). An unknown path gets 404 ([line 385](../../app/http/http_router.c#L385)). Most handlers are one line: `reply_registry_get("temp", resp)`.

---

## 4. Trace 1: `GET /temp`, every hop

Run on the board: `curl -i http://192.168.1.50/temp` (static IP default, [net_init.h:13](../../app/net/net_init.h#L13)).

| # | Where | What happens |
|---|---|---|
| 1 | lwIP tcpip thread | TCP handshake on port 80; the new connection is queued for the listener |
| 2 | [http_server.c:133](../../app/http/http_server.c#L133) | `netconn_accept()` returns the connection. (It also returns every 1 s with a timeout when nobody connects, [line 128](../../app/http/http_server.c#L128).) |
| 3 | [line 134](../../app/http/http_server.c#L134) | `sup_checkin(sup_id)`: "the HTTP task is alive". **This is the only check-in in the loop.** Remember it for note 21. |
| 4 | [line 76](../../app/http/http_server.c#L76) | receive timeout set to 3000 ms (`HTTP_RECV_TIMEOUT_MS`, [http_server.h:10](../../app/http/http_server.h#L10)) |
| 5 | [lines 39-68](../../app/http/http_server.c#L39-L68), `read_request()` | loop: `netconn_recv()` gets a chain of network buffers; copy them into the static 1024-byte `req_buf`; call the parser; repeat while it says "incomplete" |
| 6 | [http_router.c:44-134](../../app/http/http_router.c#L44-L134), `http_parse_request()` | find `\r\n\r\n`; split `GET`, `/temp`, `HTTP/1.1`; check the version; read `Content-Length` (here none, so 0); check the body is all there → `HTTP_PARSE_OK` |
| 7 | [lines 363-386](../../app/http/http_router.c#L363-L386), `http_route()` | find `/temp` in the table, method GET → `h_temp` |
| 8 | [lines 172-178](../../app/http/http_router.c#L172-L178), `reply_registry_get("temp")` | `registry_get()` writes the JSON straight into the 1536-byte response body buffer |
| 9 | [registry.c:102-112](../../app/registry/registry.c#L102-L112) → [86-100](../../app/registry/registry.c#L86-L100) | find the key, open `{`, call the getter, close `}` |
| 10 | [commands.c:37-46](../../app/registry/commands.c#L37-L46), `get_temp()` | `app_latest(&r)`: no reading yet → `REG_ERR_NO_DATA`; else `json_reading_members()` |
| 11 | [http_router.c:159-170](../../app/http/http_router.c#L159-L170), `reg_to_http()` | `REG_OK` → 200 (the full mapping is in section 5) |
| 12 | [http_response.c:24-44](../../app/http/http_response.c#L24-L44) | status line and headers into the 256-byte `hdr_buf` with `snprintf` |
| 13 | [http_server.c:97-100](../../app/http/http_server.c#L97-L100) | `netconn_write()` the header, then the body (both copied into lwIP) |
| 14 | [lines 101-105](../../app/http/http_server.c#L101-L105) | a 200 answer to a GET posts `GW_EV_REPORT` to the supervisor's state machine ("a client got data"); log `GET /temp 200` |
| 15 | [lines 137-138](../../app/http/http_server.c#L137-L138) | close and delete the connection; back to `accept` |

What the client receives (produced by the router code on the host, with a fake reading):

```
HTTP/1.1 200 OK
Content-Type: application/json
Content-Length: 51
Cache-Control: no-store
Connection: close

{"node":1,"value":25.10,"timestamp":24000,"seq":12}
```

Before the first reading exists, the same request answers:

```
HTTP/1.1 503 Service Unavailable
...
{"error":"no data","key":"temp"}
```

---

## 5. Trace 2: `POST /interval`, JSON in and JSON out

```sh
curl -i -X POST http://192.168.1.50/interval \
     -H 'Content-Type: application/json' -d '{"interval_ms":5000}'
```

[h_interval_post, http_router.c:195-220](../../app/http/http_router.c#L195-L220):

```c
json_status_t js = json_parse_object(req->body, req->body_len, &obj);   /* 1. text -> pairs        */
js = json_get_int(&obj, "interval_ms", &ms);                            /* 2. pair -> int32         */
if (ms < 0) { ... 400 ... }                                             /* 3. sign check            */
(void)snprintf(value, sizeof value, "%ld", (long)ms);                   /* 4. int -> text "5000"    */
reg_status_t st = registry_set("interval", value, resp->body, ...);     /* 5. the shared setter     */
```

then [set_interval, commands.c:56-64](../../app/registry/commands.c#L56-L64):

```c
if (!reg_parse_u32(v, SENSOR_INTERVAL_MIN_MS, SENSOR_INTERVAL_MAX_MS, &ms)) {   /* 100..60000 */
    return REG_ERR_VALUE;
}
return sensor_set_interval_ms(ms) ? REG_OK : REG_ERR_VALUE;
```

**"Why convert JSON to an integer, then back to text, then parse it again?"** Every mentee asks this. Answer: so there is exactly one place that decides whether 5000 is a valid interval, and the serial command `SET interval 5000` goes through the same place. The cost is one `snprintf` and one 10-digit parse. The benefit is that the two doors can never disagree.

### 5.1 Every answer, as the code produces it

All of these came out of the real router and registry code on the host (verification log). The registry entries were stand-ins with the same limits as `commands.c`.

| Request | Status | Body |
|---|---|---|
| `GET /interval` | 200 | `{"interval_ms":2000}` |
| `POST /interval` `{"interval_ms":5000}` | 200 | `{"interval_ms":5000}` |
| `POST /interval` `{"interval_ms":50}` | 400 | `{"error":"bad value","key":"interval"}` (below 100 ms) |
| `POST /interval` `{"interval_ms":}` | 400 | `{"error":"bad json","detail":"syntax"}` |
| `POST /interval` `{"interval_ms":"5000"}` | 400 | `{"error":"interval_ms","detail":"wrong type"}` |
| `POST /interval` `{"interval_ms":{"v":1}}` | 400 | `{"error":"bad json","detail":"nested"}` |
| `GET /nope` | 404 | `{"error":"not found","detail":"/nope"}` |
| `PUT /temp` | 405 + `Allow: GET` | `{"error":"method not allowed","detail":"PUT"}` |
| `POST /temp` | 405 + `Allow: GET` | `{"error":"method not allowed","detail":"POST"}` |
| `Transfer-Encoding: chunked` | 400 | `{"error":"bad request"}` (chunked bodies are not supported, [line 119-120](../../app/http/http_router.c#L119-L120)) |
| `Content-Length: 600` | 413 | `{"error":"request too large"}` (body limit 512) |
| `GET /temp HTTP/2.0` | 400 | `{"error":"bad request"}` (only `HTTP/1.0` and `HTTP/1.1`) |
| `GET /temp` before the first reading | 503 | `{"error":"no data","key":"temp"}` |
| headers without the final blank line, or a body shorter than `Content-Length` | (none yet) | the parser says "incomplete" and the server **keeps waiting** for more bytes. After 3 s with nothing new it answers 408 `{"error":"request timeout"}`. |

The registry's error codes map to HTTP like this ([reg_to_http, lines 159-170](../../app/http/http_router.c#L159-L170)):

| Registry | HTTP |
|---|---|
| `REG_OK` | 200 |
| `REG_ERR_UNKNOWN` | 404 |
| `REG_ERR_VALUE`, `REG_ERR_PARAM` | 400 |
| `REG_ERR_READONLY` | 405 |
| `REG_ERR_NO_DATA` | 503 |
| anything else | 500 |

**A mistake to show live:** send a body with a wrong `Content-Length` (say 24 for a 23-byte body). The parser waits for the missing byte, and the client gets a 408 three seconds later. We did this by accident while preparing this note, and it is a good lesson: `Content-Length` must be exact.

---

## 6. Every buffer has a size, and every size has a reason

| Limit | Value | Where | Lives in |
|---|---|---|---|
| whole request (line + headers + body) | 1024 B | `HTTP_REQUEST_MAX`, [http_router.h:25](../../app/http/http_router.h#L25) | static `req_buf`, [http_server.c:33](../../app/http/http_server.c#L33) |
| request body | 512 B | `HTTP_BODY_MAX`, [line 24](../../app/http/http_router.h#L24) | inside `req_buf` (zero copy) |
| path | 64 B | `HTTP_PATH_MAX`, [line 23](../../app/http/http_router.h#L23) | `http_request_t` on the task stack |
| response body | 1536 B | `HTTP_RESPONSE_BODY_MAX`, [http_server.c:27](../../app/http/http_server.c#L27) | static `body_buf` |
| response header | 256 B | `HTTP_HEADER_MAX`, [line 28](../../app/http/http_server.c#L28) | static `hdr_buf` |
| receive timeout per `netconn_recv` | 3000 ms | [http_server.h:10](../../app/http/http_server.h#L10) | |
| HTTP task stack | 1024 words = 4 KB | [http_server.c:25](../../app/http/http_server.c#L25) | static |
| JSON pairs per object | 8 | [json_parser.h:17](../../app/json/json_parser.h#L17) | `json_object_t` on the stack |
| JSON nesting when writing | 8 | [json_writer.h:23](../../app/json/json_writer.h#L23) | |
| registry entries / key length | 16 / 16 chars | [registry.h:26-27](../../app/registry/registry.h#L26-L27) | static table |
| connections | one at a time; listen backlog 1; 4 TCP PCBs in all | [lwipopts.h:39, 72](../../middleware/lwip_port/lwipopts.h#L39) | lwIP pools |

Why the request buffers can be static (shared, not per-connection): there is one HTTP task, and it serves one connection at a time. **Nothing else touches `req_buf`.** If the server ever serves two clients at once, this is the first thing that breaks. Ask mentees to say why.

---

## 7. Questions to ask mentees (with answers)

1. **Where would you add a new value, say the board's supply voltage, so both HTTP and serial can read it?**
   One `reg_entry_t` with a getter that writes `"vdd_mv":3300`, registered in `commands_init()`. For HTTP, also add one route row (`/vdd` → `reply_registry_get("vdd")`). Serial needs nothing more: `GET vdd` already works.
2. **Why does a getter write members and not a whole object?**
   So the registry adds the braces and can replace the whole output with an error object on failure, and so the same members function can be reused inside a bigger object.
3. **Why is the setter's value text and not an integer?**
   Serial delivers text. Keeping one text setter means one validation rule for both doors.
4. **A client sends `{"interval_ms":5000,"interval_ms":100}`. What happens, and why is that good?**
   `JSON_ERR_DUPLICATE`, 400. Picking either value silently would be a security and debugging problem.
5. **Why can `req_buf` be static?**
   One task, one connection at a time; nobody else uses it.
6. **Which HTTP file has no host test, and why does that matter?**
   `http_server.c`: it needs lwIP. Timing bugs live there (note 21).
7. **Why does every response say `Connection: close`?**
   The server handles one connection at a time with static buffers. Closing after each answer frees the TCP connection and the buffers for the next client, and there is no keep-alive state to track. The price: a browser opens a new TCP connection for every request.

---

## 8. Homework and reading

**Do:**
1. `make test` and read `tests/test_http.c`. Pick one check and break the router on purpose so it fails.
2. Add a read-only registry key `uptime_s` in a scratch branch; read it with `curl` and with `GET uptime_s` on the serial link.
3. Send each request from the table in section 5.1 with `curl -i` on the board and compare the answers.
4. Send a request with a wrong `Content-Length` and time the 408.

**Read:**
- RFC 9110 (HTTP semantics): status codes 200, 400, 404, 405 (and the `Allow` header), 408, 413, 503.
- RFC 9112 (HTTP/1.1 message syntax): request line, `Content-Length`, why `Transfer-Encoding: chunked` exists.
- RFC 8259 (JSON): the grammar is two pages long; read it once.
- lwIP `netconn` API: `netconn_accept`, `netconn_recv`, `netconn_write`, `netconn_set_recvtimeout` (in `third_party/lwip/src/api/api_lib.c`).
- In this repo: [01-json-module.md](01-json-module.md), [low-level/app-registry.md](low-level/app-registry.md), [05-lwip-architecture.md](05-lwip-architecture.md).

---

## 9. Verification log

| Claim | How it was checked |
|---|---|
| Every request/response in sections 4 and 5.1 | a host program in the session scratchpad linked the repo's `http_router.c`, `http_response.c`, `registry.c`, `json_writer.c`, `json_parser.c`, `json_reading.c` (unchanged), registered stand-in `temp` and `interval` entries with the same limits as `commands.c` (100..60000 ms), and printed the header plus body for each request |
| The wrong-`Content-Length` case | happened by accident in that program (24 declared, 23 sent): the parser returned "incomplete" |
| Host test counts | `make -C tests` on 2026-12-26: test_json 73, test_registry 74, test_http 82 checks, all pass (1053 checks across the 10 suites) |
| `history` vs `log` keys | [storage_task.c:97-99](../../app/storage/storage_task.c#L97-L99), [commands.c:168](../../app/registry/commands.c#L168), [http_router.c:237](../../app/http/http_router.c#L237) |
| Not done | nothing was run on the board in this session |
