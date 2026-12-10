# Low-Level Code Decode: `app/registry/` (Unified GET-SET Command Bus)

**Files covered:** [registry.h](../../../app/registry/registry.h), [registry.c](../../../app/registry/registry.c), [commands.h](../../../app/registry/commands.h), [commands.c](../../../app/registry/commands.c).

---

## 1. Function Categories & Internal Flows

`app/registry/` acts as the **single command router** behind both the HTTP REST API and the Serial Protocol. `registry.c` is **pure C** (host tested by `test_registry`, 74 checks), while `commands.c` binds the gateway's live subsystems into it.

### Category A — Static Table Registration & Lookup ([registry.c](../../../app/registry/registry.c))
- `static const reg_entry_t *table[REG_MAX_ENTRIES]` (`REG_MAX_ENTRIES = 16U`, `REG_KEY_MAX = 16U`).
- `registry_register(e)`: Validates non-NULL entry, non-empty key $\le 16$ chars, at least one of `get` or `set` non-NULL, no duplicate keys (`REG_ERR_DUPLICATE`), and room in table (`REG_ERR_FULL`). Stores pointer (caller's `reg_entry_t` must be `static const`).
- `registry_find(key)`, `registry_count()`, `registry_clear()` (host tests), `reg_status_str(st)`.

### Category B — JSON-Wrapped Execution Engine (`registry.c`)
- `registry_get(key, out, size)`:
  - Looks up key (`REG_ERR_UNKNOWN`), checks `e->get != NULL` (`REG_ERR_WRITEONLY`), then `run_get()`:
  - Opens a `json_writer_t` on `out`, emits `{`, calls `e->get(&w, e->ctx)` (which writes key/value members), emits `}`, and checks `jw_finish(&w)`. On any error, `fail()` overwrites `out` with `{"error":"<reason>","key":"<key>"}`.
- `registry_set(key, value, out, size)`:
  - Checks key exists (`REG_ERR_UNKNOWN`), `e->set != NULL` (`REG_ERR_READONLY`), `value != NULL` (`REG_ERR_VALUE`), calls `e->set(value, e->ctx)`.
  - If write-only (`e->get == NULL`), responds with `{"ok":true}`; otherwise calls `run_get(e, out, size)` so **every `SET` automatically echoes back the new JSON state**.
- `registry_list(out, size, with_help)`: Builds `{"keys":[{"key":"...","rw":"r|w|rw",("help":"...")}, ...]}`.
- `reg_parse_u32(s, min, max, out)`: Strict unsigned decimal parser with overflow and `[min, max]` range checks.

### Category C — Gateway Command Table ([commands.c](../../../app/registry/commands.c))
`commands_init()` registers 6 core keys (before scheduler start):

| Key | R/W | Getter (`json_writer_t *`) | Setter (`const char *value`) |
|---|---|---|---|
| `temp` | `r` | `get_temp`: calls `app_latest(&r)` (`REG_ERR_NO_DATA` if none) + `json_reading_members()` | — |
| `interval` | `rw` | `get_interval`: `sensor_get_interval_ms()` | `set_interval`: `reg_parse_u32(..., 100, 60000)` $\rightarrow$ `sensor_set_interval_ms()` |
| `node` | `rw` | `get_node`: `sensor_get_node_id()` | `set_node`: `reg_parse_u32(..., 1, 65535)` $\rightarrow$ `sensor_set_node_id()` |
| `log` | `rw` | `get_log`: emits `"default":"info"` + only modules differing from default (keeps response $\le 200$ B) | `set_log`: `"debug"` (all modules) or `"<mod> <lvl>"` via `log_set_level()` |
| `status` | `r` | `get_status`: `uptime_ms`, `readings`, `dropped`, `log_dropped`, `state`, `sensor`, `link`, `ip`, `heap_free`, `heap_min` | — |
| `version` | `r` | `get_version`: `FW_VERSION`, `tskKERNEL_VERSION_NUMBER`, `LWIP_VERSION_STRING` | — |

*(Optional modules register additional keys at startup: `storage_task` adds `"history"`, `mqtt_demo` adds `"mqtt"`, `ota_task` adds `"ota"` & `"ota_url"`.)*

---

## 2. Interactions with Other Modules

```mermaid
flowchart TB
    HTTP["app/http/http_router.c<br/>GET /temp,/interval,/status,/version,/log<br/>POST /interval,/ota"] --> REG["registry.c"]
    PROTO["app/proto/proto_task.c<br/>GET / SET / list"] --> REG
    REG <--> JW["app/json/json_writer.c"]
    CMD["commands.c"] --> APP["app_task (app_latest, count)"]
    CMD --> SENS["sensor_task (interval, node, dropped)"]
    CMD --> LOG["log (mod_level, log_dropped)"]
    CMD --> NET["net_init (link, ip)"]
    CMD --> SUP["supervisor (gw_state)"]
    STO["storage_task (history)"] -. "registry_register()" .-> REG
    DEMO["mqtt_demo / ota_task"] -. "registry_register()" .-> REG
```

---

## 3. FreeRTOS as the Backbone

- **Lock-free read-only table after boot:** `commands_init()`, `storage_start()`, and `demo_start()` register all `reg_entry_t` entries **before `vTaskStartScheduler()`**. Once multitasking begins, `table[]` is never mutated—so `http` (`prio 2`) and `proto` (`prio 2`) can read/traverse `table[]` concurrently with **zero mutex overhead**.
- **Execution context = Caller's Task:** `registry_get`/`registry_set` run directly on the `http` or `proto` task stack. Thread safety is therefore delegated to each backend module:
  - `app_latest(&r)` and `get_history()` use `taskENTER_CRITICAL()`/`EXIT_CRITICAL()`.
  - `sensor_set_interval_ms()` calls `xTimerChangePeriod(..., 10 ms)` (posts safely to FreeRTOS Timer Service task).
  - `set_ota()` pushes to `ota_task`'s static FreeRTOS queue (`xQueueSend`).
  - `get_status()` reads FreeRTOS runtime metrics: `xTaskGetTickCount()`, `xPortGetFreeHeapSize()`, and `xPortGetMinimumEverFreeHeapSize()`.

---

## Substack Code-Level Deep-Dive Angles
- **One table, two transports:** How a 186-line pure-C registry makes HTTP REST endpoints and framed UART commands behave identically with unified JSON error objects.
- **"Init before scheduler" immutability:** Eliminating read-write locks on a shared command table by registering all entries prior to `vTaskStartScheduler()`.
- **Why `get_log` omits modules at the default level:** A concrete example of designing JSON schemas around the 200-byte serial packet ceiling (`PROTO_VALUE_MAX`).
