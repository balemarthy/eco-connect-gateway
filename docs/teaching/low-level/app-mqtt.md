# Low-Level Code Decode: `app/mqtt/` (coreMQTT + lwIP Netconn Transport)

**Files covered:** [core_mqtt_config.h](../../../app/mqtt/core_mqtt_config.h), [mqtt_transport_lwip.h](../../../app/mqtt/mqtt_transport_lwip.h), [mqtt_transport_lwip.c](../../../app/mqtt/mqtt_transport_lwip.c), [mqtt_demo.c](../../../app/mqtt/mqtt_demo.c), [app_config.h](../../../app/config/app_config.h).

*(Compiled only when `make DEMO=mqtt` is selected; `DEMO=none` links 0 bytes of `app/mqtt/` or `third_party/coreMQTT/`.)*

---

## 1. Function Categories & Internal Flows

### Category A — Transport Adapter Bridging Byte-Stream `coreMQTT` to Packet-Based `netbuf` ([mqtt_transport_lwip.c](../../../app/mqtt/mqtt_transport_lwip.c))
`coreMQTT` requests exact byte lengths (`recv` 1 byte for fixed header, then remaining length bytes, then payload), whereas lwIP `netconn_recv()` yields whole `netbuf` chains. `struct NetworkContext` bridges this impedance mismatch using `{ conn, rx, rx_off }`:

| Function | Low-Level Behavior |
|---|---|
| `mqtt_transport_connect(ctx, ipv4, port)` | Converts literal IPv4 (`ipaddr_aton` — `LWIP_DNS=0`), allocates `netconn_new(NETCONN_TCP)`, sets `recvtimeout = 10 ms` & `sendtimeout = 2000 ms`, calls `netconn_connect()` (blocks up to ~20 s on silent host: 6 SYN retries $\times$ 3 s RTO). |
| `mqtt_transport_recv(ctx, buf, len)` | Loops until `got == len`: if `ctx->rx` is `NULL`, if `got > 0` returns immediately (don't stall partial reads), else calls `netconn_recv()`. Copies `min(avail, len - got)` from current `netbuf` fragment via `netbuf_data()`, advances `rx_off`, and steps through chained pbufs with `netbuf_next()` before calling `netbuf_delete()`. Returns `0` on `ERR_TIMEOUT` (tells `coreMQTT` "no bytes yet"), `-1` on closed/reset. |
| `mqtt_transport_send(ctx, buf, len)` | Calls `netconn_write_partly(ctx->conn, buf, len, NETCONN_COPY, &written)`. Returns `(int32_t)written` if `ERR_OK` or `written > 0`, `0` on `ERR_WOULDBLOCK`, `-1` on fatal socket error. |
| `mqtt_transport_close(ctx)` | Frees any partially consumed `ctx->rx`, then `netconn_close()` + `netconn_delete()`. |

### Category B — `coreMQTT` Hooks & Session Lifecycle ([mqtt_demo.c](../../../app/mqtt/mqtt_demo.c))
- **Logging & Clock Hooks:** `mqtt_log_error` / `mqtt_log_warn` (wired by `LogError`/`LogWarn` macros in [core_mqtt_config.h](../../../app/mqtt/core_mqtt_config.h) to `LOG_MOD_DEMO`), `now_ms()` returning `(uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS)`, and `on_event()` counting `MQTT_PACKET_TYPE_PUBACK` into `n_acked`.
- **`session_open()`:** Builds `topic` (`"eco/<node>/temp"`) and `client_id` (`"eco-gw-<node>"`) from `sensor_get_node_id()`. Opens TCP, calls `MQTT_Init()` with static `net_buf[512]`, initializes QoS 1 state (`MQTT_InitStatefulQoS` with `outgoing[4]`), and sends `CONNECT` (`MQTT_Connect`, clean session, 60 s keep-alive).
- **`publish_latest()`:** Calls `app_latest(&r)` (returns `true` silently if no sample yet), serializes JSON via `json_reading_write()`, acquires packet ID (`MQTT_GetPacketId()` for QoS 1), and calls `MQTT_Publish()`.
- **Main State Machine (`mqtt_task`):** `MQ_WAIT_NET` (`!net_is_up()`) $\rightarrow$ `MQ_CONNECTING` (`session_open()`) $\rightarrow$ `MQ_CONNECTED` (every `100 ms`: `sup_checkin`, `MQTT_ProcessLoop()` for keep-alive/PUBACKs, publish every `10000 ms`) $\rightarrow$ `MQ_BACKOFF` (exponential backoff `2 s` $\rightarrow$ `4 s` $\rightarrow$ ... capped at `60 s`, checking in with supervisor every `100 ms` inside `wait_ms()`).
- **Registry Integration:** `get_mqtt()` exposes `"mqtt"` key (`state`, `broker`, `port`, `topic`, `qos`, `connects`, `published`, `acked`, `errors`).

---

## 2. Interactions with Other Modules

```mermaid
flowchart LR
    APP["app_task.c<br/>app_latest()"] --> MQTT["mqtt_task (prio 2)"]
    SENS["sensor_task.c<br/>sensor_get_node_id()"] --> MQTT
    JSON["app/json/json_reading.c<br/>json_reading_write()"] --> MQTT
    NET["app/net/net_init.c<br/>net_is_up()"] --> MQTT
    MQTT --> CMQTT["third_party/coreMQTT<br/>MQTT_Init/Connect/Publish/ProcessLoop"]
    CMQTT --> TR["mqtt_transport_lwip.c<br/>netconn + partial netbuf cursor"]
    TR --> LWIP["lwIP tcpip thread (prio 4)"]
    REG["registry.c (GET mqtt)"] --> MQTT
    LOG["log.c (LOG_MOD_DEMO)"] <-- "LogError / LogWarn" --- CMQTT
```

---

## 3. FreeRTOS as the Backbone

- **Task & Priority:** Static `mqtt` task (`DEMO_TASK_STACK_WORDS = 1024` words = 4 KB, priority `tskIDLE_PRIORITY + 2`, same tier as `http` and `proto`).
- **Supervisor Window & Blocking Connect:** Registered with `MQTT_SUP_WINDOW_MS = 30000U` (`30 s`) specifically because `netconn_connect()` against an unreachable broker blocks for ~20 s in lwIP's SYN retry loop (`6 * 3 s`). Inside `wait_ms()`, long backoffs are sliced into `100 ms` `vTaskDelay()` steps so `sup_checkin()` never misses its deadline.
- **No extra FreeRTOS queues/mutexes in `app/mqtt/`:** All `coreMQTT` state (`MQTTContext_t`, `net_buf`, `outgoing[]`) is owned exclusively by `mqtt_task`; `get_mqtt()` reads volatile counters/strings directly, and `app_latest()` provides thread-safe reading access via `app_task`'s critical section.
- **Build-system detail ([Makefile L265](../../../Makefile#L265)):** `coreMQTT` `.o` files are compiled with `-DNDEBUG` so `coreMQTT`'s internal `assert()` checks don't pull newlib's `fprintf` / `__assert_func` into flash.

---

## Substack Code-Level Deep-Dive Angles
- **The `netbuf` $\leftrightarrow$ byte-stream adapter:** How 3 fields (`conn`, `rx`, `rx_off`) in `mqtt_transport_lwip.c` bridge lwIP's chained `pbuf`s to `coreMQTT`'s exact-byte `recv()` contract with zero dynamic allocation.
- **Watchdog-safe exponential backoff:** Why `wait_ms()` chunks a 60-second reconnect delay into 100 ms `vTaskDelay()` slices calling `sup_checkin()`.
