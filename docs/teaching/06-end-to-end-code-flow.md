# 06 — End-to-End Code Flow Walkthrough

## Session Goal
Connect all the individual modules (`app/io/`, `app/json/`, `app/proto/`, `lwIP`, `registry`, `sensor`, `app`, `storage`, `supervisor`) into **five continuous execution flows** so developers understand *what runs, in what order, and how tasks communicate* from reset to steady-state operation.

---

## 1. Flow 1: Boot & Bring-Up (`main()` $\rightarrow$ `vTaskStartScheduler()`)

Walk through [app/main.c](../../app/main.c) top to bottom:

```mermaid
sequenceDiagram
    participant CPU as Reset / main()
    participant HAL as HAL + Clock + Board
    participant IO as app/io (/UART2/, /SPI2/)
    participant RTOS as FreeRTOS Kernel
    participant TASKS as Tasks (sup, tcpip, sensor, app, storage, proto, http, hb)

    CPU->>HAL: HAL_Init() (TIM11 tick, NVIC prio group 4)
    CPU->>HAL: clock_init() (100 MHz), board_init(), iwdg_caused_reset()
    CPU->>IO: io_open("/UART2/", 0) -> polled mode while scheduler stopped
    CPU->>RTOS: log_init() (creates static log queue + log task; BASEPRI raised!)
    Note over CPU,RTOS: From here until vTaskStartScheduler(), BASEPRI masks prio 5..15 (incl. TIM11).<br/>NO HAL_Delay() or SPI/I2C timeouts allowed in main()!
    CPU->>IO: io_write(con, "Eco-Connect boot\r\n") (polled fallback)
    CPU->>TASKS: sup_start() -> commands_init() -> io_open("/SPI2/", 0)
    CPU->>TASKS: net_init() -> tcpip_init(tcpip_ready)
    CPU->>TASKS: sensor_start(), app_start(), storage_start(), proto_start(), http_server_start(), heartbeat_start()
    CPU->>RTOS: vTaskStartScheduler()
    Note over RTOS,TASKS: BASEPRI cleared; TIM11 + USART1/2 + EXTI4 IRQs active.<br/>Slow hardware bring-up (ENC28J60 in tcpip, W25Q in storage) runs now!
```

### Why Hardware Bring-Up Happens Inside Tasks, Not `main()`
1. As soon as `log_init()` calls `xQueueCreateStatic()`, FreeRTOS raises `BASEPRI` to `configMAX_SYSCALL_INTERRUPT_PRIORITY` (priority 5) until `vTaskStartScheduler()` starts the first task.
2. Because `TIM11` (HAL's 1 ms tick) is at priority 15, `HAL_GetTick()` stops incrementing during the rest of `main()`.
3. Therefore, `main()` only creates tasks/queues/handles and never waits on `ENC28J60` or `W25Q` delays—`tcpip_ready()` initializes ENC28J60 (`enc28j60_init`), and `storage_task()` initializes W25Q (`w25q_init` + `f_mount`).

---

## 2. Flow 2: Sensor Reading Pipeline (Timer $\rightarrow$ `app_task` $\rightarrow$ `storage` & `registry`)

This is the core data pipeline of the gateway ([sensor_task.c](../../app/sensor/sensor_task.c) $\rightarrow$ [app_task.c](../../app/core/app_task.c) $\rightarrow$ [storage_task.c](../../app/storage/storage_task.c)):

```mermaid
flowchart LR
    TMR["sample timer (prio 6)<br/>every interval_ms (default 2000 ms)"] -- "xTaskNotifyGive(task)" --> SENS["sensor task (prio 3)<br/>src->read_centi_c()"]
    SENS -- "push_newest() into<br/>readings queue (depth 8)<br/>(drops oldest if full)" --> APP["app task (prio 3)<br/>xQueueReceive(q, &r, 1000 ms)"]
    APP -- "1. gw_post(READING_OK / FAIL)" --> SUP["supervisor + FSM (prio 1)"]
    APP -- "2. critical section copy" --> LATEST[("latest reading_t<br/>app_latest()")]
    APP -- "3. storage_submit(&r)<br/>storage queue (depth 8)" --> STO["storage task (prio 1)<br/>tail_push() + f_write() JSONL"]
    APP -- "4. json_reading_write()<br/>LOG_I / LOG_D" --> LOG["log task (prio 1)<br/>/UART2/ TX char queue"]
```

Step-by-step execution of **one reading**:
1. **Timer fires:** FreeRTOS timer service task (prio 6) runs `sample_timer_cb()`, which immediately calls `xTaskNotifyGive(task)` so the slow bus read never blocks other timers.
2. **Sensor samples:** `sensor_task` (prio 3) wakes from `ulTaskNotifyTake(..., 1000 ms)` (it wakes at least every 1 s to call `sup_checkin()` even if `interval_ms` is 60 s). It calls `src->read_centi_c(&v)` (`sim_read` or `i2c_sensor_read` on `/I2C1/`), builds a 20-byte `reading_t`, and calls `push_newest(&r)`—if the 8-item `readings` queue is full, it discards the oldest item and increments `dropped`.
3. **App fans out:** `app_task` (prio 3) receives `reading_t` from `readings` queue and:
   - Posts `GW_EV_READING_OK` or `GW_EV_READING_FAIL` to the supervisor's event queue (`gw_post()`).
   - Saves `latest = r` under `taskENTER_CRITICAL()` (read later by `GET temp`).
   - Calls `storage_submit(&r)` (non-blocking send to `storage` queue).
   - Formats JSON via `json_reading_write()` and sends a log line to `log` queue (`log_task` drains it out `/UART2/` TX character queue).
4. **Storage persists:** `storage_task` (prio 1) receives `MSG_READING` from its queue:
   - Pushes `r` into the 8-entry circular RAM tail (`tail[]`, served by `GET /log`).
   - If W25Q + FatFs mounted, serializes `r` with `json_reading_write()` + `'\n'`, appends to `READINGS.LOG` (`f_write`), calls `f_sync` every 16 lines (`STORAGE_SYNC_EVERY`), and rotates `READINGS.LOG` $\rightarrow$ `READINGS.OLD` at 256 KB.

---

## 3. Flow 3: Incoming Requests (Serial USART1 & HTTP :80 $\rightarrow$ Registry)

Both external interfaces converge on the **exact same `registry` table** ([commands.c](../../app/registry/commands.c) + [registry.c](../../app/registry/registry.c)):

```mermaid
flowchart TB
    subgraph SERIAL["Serial Path (USART1 PA9/PA10)"]
        U1_ISR["USART1_IRQHandler<br/>RXNE -> io_cb_put_from_isr"] --> PROTO["proto_task (prio 2)<br/>io_read(/UART1/, 32 B)"]
        PROTO --> RXFEED["proto_rx_feed()<br/>$...*CS state machine"]
        RXFEED --> PKTDEC["proto_packet_decode()<br/>OP TYPE LL VALUE"]
    end

    subgraph HTTP["Network Path (ENC28J60 / lwIP)"]
        EXTI["EXTI4 ISR -> enc_rx (prio 5)<br/>pbuf_alloc + tcpip_input"] --> TCPIP["tcpip thread (prio 4)<br/>TCP/IP stack"]
        TCPIP -- "netconn_recv()" --> HTTPT["http_task (prio 2)<br/>http_parse_request()"]
        HTTPT --> ROUTER["http_route()<br/>json_parse_object() on POST"]
    end

    PKTDEC -- "GET / SET" --> REG["registry_get() / registry_set()<br/>json_writer_t -> JSON string"]
    ROUTER -- "GET / POST" --> REG
    REG -- "commands.c callbacks" --> TARGET["app_latest() | sensor_set_interval_ms()<br/>log_set_level() | storage tail"]
    REG -- "gw_post(GW_EV_REPORT) on GET" --> SUP["supervisor FSM"]
    REG -- "RSP J / ERR J frame" --> U1_TX["io_write(/UART1/) polled TX"]
    REG -- "HTTP/1.1 JSON response" --> NET_TX["netconn_write() -> tcpip -> SPI2"]
```

### Trace Example: Changing Sampling Interval to `5000 ms`
- **Via Serial:** Host sends `$SET S 0D interval 5000*A2\r\n` $\rightarrow$ `USART1` ISR puts bytes in `/UART1/` circular buffer $\rightarrow$ `proto_task` wakes on binary semaphore $\rightarrow$ `proto_rx_feed()` validates `*A2` $\rightarrow$ `proto_packet_decode()` extracts `SET`, `"interval 5000"` $\rightarrow$ `handle()` splits at space $\rightarrow$ `registry_set("interval", "5000", ...)` $\rightarrow$ `set_interval()` calls `sensor_set_interval_ms(5000)` (`xTimerChangePeriod`) $\rightarrow$ `get_interval()` writes `{"interval_ms":5000}` via `jw_kv_uint()` $\rightarrow$ `proto_build_frame()` replies `$RSP J 14 {"interval_ms":5000}*..`.
- **Via HTTP:** Client sends `POST /interval` with body `{"interval_ms":5000}` $\rightarrow$ `enc_rx` reads frame from ENC28J60 into `PBUF_POOL` $\rightarrow$ `tcpip` delivers TCP payload to `http_task` $\rightarrow$ `http_parse_request()` finds `\r\n\r\n` + `Content-Length` $\rightarrow$ `h_interval_post()` calls `json_parse_object()` + `json_get_int("interval_ms")` $\rightarrow$ calls `registry_set("interval", "5000", ...)` $\rightarrow$ sends `200 OK` with `{"interval_ms":5000}` via `netconn_write()`.

---

## 4. Flow 4: Shared `/SPI2/` Arbitration Between Ethernet & Flash

Two independent tasks talk to two different chips on the **same SPI2 wires** (`PB13` SCK, `PB14` MISO, `PB15` MOSI):
- `enc_rx` (prio 5) & `tcpip` (prio 4) talk to **ENC28J60** (`CS = PB12`, index `IO_SPI2_CS_ENC28J60`).
- `storage` (prio 1) talks to **W25Q Flash** (`CS = PB1`, index `IO_SPI2_CS_W25Q`).

How `app/io/` prevents bus collisions (and priority inversion):
1. `/SPI2/` is opened in `IO_MODE_ZERO_COPY`, which uses a **FreeRTOS Mutex** (supporting priority inheritance).
2. If `storage` (prio 1) holds `/SPI2/` while writing a log page to W25Q and `enc_rx` (prio 5) wakes on `EXTI4` and requests `IO_IOCTL_OBTAIN_WRITE_MUTEX`:
   - `enc_rx` blocks on the mutex, and FreeRTOS temporarily boosts `storage` to priority 5 so it finishes its W25Q transaction quickly and releases the mutex!
   - `IO_IOCTL_SPI_SELECT` refuses to assert another CS if one is already active, and `IO_IOCTL_RELEASE_WRITE_MUTEX` guarantees CS is deselected first.

---

## 5. Flow 5: Health Supervision, Gateway FSM & Watchdog

Every 250 ms (`SUP_PERIOD_MS`), [supervisor_task](../../app/core/supervisor.c) (lowest priority `tskIDLE_PRIORITY + 1`) runs this loop:

```mermaid
flowchart TD
    Q["Drain ev_q (wait up to 250 ms)<br/>Apply events via gw_fsm_apply()"] --> IDLE_CHK{"fsm.reporting and<br/>>10 s since last GW_EV_REPORT?"}
    IDLE_CHK -- yes --> EV_IDLE["apply(GW_EV_REPORT_IDLE)<br/>REPORTING -> CONNECTED"]
    IDLE_CHK -- no --> TCPIP_CHK
    EV_IDLE --> TCPIP_CHK["Probe lwIP tcpip thread via<br/>tcpip_try_callback(tcpip_alive)"]
    TCPIP_CHK --> LOOP["Check every registered task's window:<br/>hb 2s, net 2s, sensor/app/proto/tcpip 3s, http 8s, storage 30s"]
    LOOP -- "all within window" --> FEED["iwdg_feed() (2 s IWDG)"]
    LOOP -- "any task missed" --> STALL["Log error, apply(GW_EV_TASK_STALL -> FAULT)<br/>Stop feeding IWDG -> MCU resets in <= 2 s!"]
```

### Priority Order of FSM States ([gateway_fsm.c](../../app/core/gateway_fsm.c))
`derive()` evaluates system conditions in strict priority order—no fragile state-pair matrix needed:
1. `stalled || fail_run >= 3` $\rightarrow$ **`GW_FAULT`** (sticky if task stalled; clears on next `READING_OK` if sensor fault).
2. `!have_reading` $\rightarrow$ **`GW_IDLE`**
3. `!link_up` $\rightarrow$ **`GW_SAMPLING`**
4. `reporting` (client got data in last 10 s) $\rightarrow$ **`GW_REPORTING`**
5. Otherwise $\rightarrow$ **`GW_CONNECTED`**

*(Bonus visual feedback: [task_heartbeat.c](../../app/task_heartbeat.c) blinks `LD2` at `500 ms` normally, `100 ms` in `GW_FAULT`, and holding `B1` for 3 seconds triggers `stall_forever()` so you can demonstrate the supervisor + IWDG reset live!)*
