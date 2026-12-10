# Low-Level Code Decode: `app/io/` (Peripheral IO Layer)

**Files covered:** [io.h](../../../app/io/io.h), [io_driver.h](../../../app/io/io_driver.h), [io_mode.h](../../../app/io/io_mode.h), [io_core.c](../../../app/io/io_core.c), [io_mode_polled.c](../../../app/io/io_mode_polled.c), [io_mode_circ_buf.c](../../../app/io/io_mode_circ_buf.c), [io_mode_char_queue.c](../../../app/io/io_mode_char_queue.c), [io_mode_zero_copy.c](../../../app/io/io_mode_zero_copy.c), [io_stm32f4.h](../../../app/io/io_stm32f4.h), [io_uart.c](../../../app/io/io_uart.c), [io_spi.c](../../../app/io/io_spi.c), [io_i2c.c](../../../app/io/io_i2c.c), [io_board.h](../../../app/io/io_board.h), [io_board_f411.h](../../../app/io/io_board_f411.h), [io_board.c](../../../app/io/io_board.c).

---

## 1. Function Categories & Internal Flows

### Category A — Public POSIX-Style Dispatch & Diagnostics ([io_core.c](../../../app/io/io_core.c), [io.h](../../../app/io/io.h))
| Function | Role & Low-Level Flow |
|---|---|
| `io_open(path, flags)` | Rejects `flags != 0`; validates `path` (`io_path_valid`: `"/[A-Z0-9_]+/"`, max 16 chars) and looks up index (`io_find`). If `p->is_open`, returns existing singleton `io_handle_t` immediately. On first open, initializes `io_peripheral_t` fields, calls `drv->open(p)`, then applies board default TX/RX modes via `set_mode()`. |
| `io_write(h, buf, len)` | Checks `is_open` (`IO_ERR_NOT_READY`), `buf != NULL` (`IO_ERR_PARAM`). If `tx_mode == IO_MODE_ZERO_COPY`, enforces `io_zc_caller_holds(&h->zc)` (`IO_ERR_NOT_OWNER`). Dispatches to `drv->write(h, buf, len)` and updates `h->stats.tx_bytes` and `h->stats.timeouts`. |
| `io_read(h, buf, len)` | Same upfront checks, dispatches to `drv->read(h, buf, len)`, updates `h->stats.rx_bytes` and `h->stats.timeouts`. |
| `io_ioctl(h, request, value)` | Runs `io_ioctl_check()` first. Handles mode switches (`set_mode()`), write-mutex lifecycle (`OBTAIN`/`WAIT_PREVIOUS`/`RELEASE`), timeouts, buffer clear/drain, `GET_LAST_STATUS`, and `GET_STATS` directly; forwards hardware-specific requests (`SET_SPEED`, `SET_INTERRUPT_PRIORITY`, `SPI_*`, `I2C_*`) to `drv->ioctl()`. |
| `io_status_str(st)` / `io_path(h)` | Pure lookup helpers for logging. |
| `io_panic_puts(s)` | Defined in [io_uart.c](../../../app/io/io_uart.c): clears `USART_CR1_TXEIE` on `IO_BOARD_CONSOLE_UART` (`USART2`) and busy-waits `SR.TXE` / `SR.TC` directly, bypassing both FreeRTOS and `io_core`. |

### Category B — Upfront Validation & Mode State Machine ([io_core.c](../../../app/io/io_core.c))
- `io_mode_allowed(type, tx, m)`:
  - `POLLED`: all types, TX & RX.
  - `ZERO_COPY`: all types, **TX only** (used as bus lock on SPI/I2C).
  - `CHAR_QUEUE`: `IO_TYPE_UART` only (TX & RX).
  - `CIRC_BUF`: `IO_TYPE_UART`, **RX only**.
- `io_ioctl_check(d, req, val)`: Validates peripheral type, parameter bounds (`IO_UART_BAUD_MIN..MAX`, `IO_SPI_HZ_MIN..MAX`, `IO_I2C_HZ_MIN..MAX`, `IO_IRQ_PRIO_MIN..MAX = 5..15`, `IO_I2C_ADDR_MIN..MAX = 0x08..0x77`, `v < d->cs_count`), reserve limits (`tx_reserved`/`rx_reserved`), power-of-two ring size, and non-NULL pointers **before** touching any driver.
- `set_mode(p, tx, m, len)`:
  1. Rejects with `IO_ERR_STATE` if `tx && io_zc_held(&p->zc)`.
  2. Temporarily forces direction to `IO_MODE_POLLED` and invokes `drv->mode_changed(p, tx)` so the driver masks that direction's IRQ while rebuilding.
  3. Initializes mode object (`io_zc_init`, `io_cq_init`, or `io_cb_init`). On error, leaves direction safely in `IO_MODE_POLLED`.
  4. Commits `tx_mode` / `rx_mode` and invokes `drv->mode_changed(p, tx)` to re-enable IRQ if needed.

### Category C — The Four Transfer-Mode Engines (`io_mode_*.c`)
1. **Polled ([io_mode_polled.c](../../../app/io/io_mode_polled.c)):**
   - `io_polled_wait(ready_fn, ctx, timeout_ms)`: loops on `ready(ctx)` checking `(uint32_t)(io_port_ms() - t0) > timeout_ms`, with one final `ready(ctx)` re-check on timeout expiration.
2. **Circular Buffer RX ([io_mode_circ_buf.c](../../../app/io/io_mode_circ_buf.c)):**
   - `io_cb_size_ok()`, `io_cb_init()`, `io_cb_put_from_isr()`, `io_cb_read()`, `io_cb_count()`, `io_cb_clear()`.
   - Single-producer (ISR writes `head`) / single-consumer (task writes `tail`) lock-free ring using free-running `uint32_t` indices masked with `size - 1U`. `io_cb_read()` returns immediately once $\ge 1$ byte is available, or `IO_ERR_TIMEOUT` after `timeout_ms`.
3. **Character Queue ([io_mode_char_queue.c](../../../app/io/io_mode_char_queue.c)):**
   - `io_cq_init()`, `io_cq_write()`, `io_cq_read()`, `io_cq_get_from_isr()`, `io_cq_put_from_isr()`, `io_cq_count()`, `io_cq_wait_empty()`, `io_cq_clear()`.
   - Queue item size = 1 byte; fixed length on first creation (`IO_ERR_STATE` if re-selected with different length). `io_cq_write()` calls `kick(ctx)` (`USART_CR1_TXEIE`) before blocking when full and once at the end.
4. **Zero Copy / Write Mutex ([io_mode_zero_copy.c](../../../app/io/io_mode_zero_copy.c)):**
   - `io_zc_init(zc, isr_release)`, `io_zc_obtain()`, `io_zc_release()`, `io_zc_pass_to_isr()`, `io_zc_release_from_isr()`, `io_zc_caller_holds()`, `io_zc_held()`, `io_zc_wait_complete()`.
   - Two distinct personalities: `isr_release == false` creates a FreeRTOS **Mutex** (SPI/I2C bus lock with priority inheritance); `isr_release == true` creates a **Binary Semaphore** pre-given once so UART TX ISR can call `io_zc_release_from_isr()`.

### Category D — STM32F4 Hardware Drivers & Board Expansion
- **Board X-Macro Table ([io_board_f411.h](../../../app/io/io_board_f411.h) + [io_board.c](../../../app/io/io_board.c)):** `IO_BOARD_DEVICES(X)` expands into `const io_*_hw_t`, `priv_*` HAL handles, `tx_*[txr]`/`rx_*[rxr]` (zero-length arrays cost 0 B when `txr`/`rxr == 0`), `const io_desc_t devices[]`, and `io_peripheral_t ctl[]`.
- **UART ([io_uart.c](../../../app/io/io_uart.c)):** `uart_open`, `uart_write` (polled / char-queue / zero-copy), `uart_read` (circ-buf / char-queue / polled), `uart_ioctl` (`SET_SPEED`, `SET_INTERRUPT_PRIORITY`), `uart_mode_changed`, and shared `uart_isr` for `USART1`/`2`/`6` (reads `SR` then `DR` to clear `ORE`/`FE`/`NE` flags, drops `FE`/`NE` bytes, feeds RX ring/queue, drains TX queue or `zc_next`).
- **SPI ([io_spi.c](../../../app/io/io_spi.c)):** `spi_open` (drives all CS pins high before clocking bus!), `spi_write` / `spi_read` / `IO_IOCTL_SPI_TRANSFER` (register-level `DR` full-duplex loop), `IO_IOCTL_SPI_SELECT` / `DESELECT` (waits `SPI_SR_BSY` clear before raising CS), `reconfigure()` (disables `SPE`, updates `BR`/`CPOL`/`CPHA`, re-enables `SPE`). On `RELEASE_WRITE_MUTEX`, automatically deselects any forgotten CS.
- **I2C ([io_i2c.c](../../../app/io/io_i2c.c)):** `i2c_open` (`GPIO_MODE_AF_OD`), `i2c_write` / `i2c_read`, `IO_IOCTL_I2C_WRITE_READ` (`HAL_I2C_Mem_Read` with 8/16-bit reg address), `bus_recover()` (9 open-drain SCL pulses + STOP + `HAL_I2C_Init` on `HAL_TIMEOUT` without `AF`, `BERR`, `ARLO`, or `HAL_BUSY`).

---

## 2. Interactions with Other Modules

```mermaid
flowchart LR
    MAIN["app/main.c<br/>/UART2/ banner, /SPI2/ open"] --> IO["app/io/ (io_open/read/write/ioctl)"]
    LOG["app/log/log.c<br/>/UART2/ TX char queue"] --> IO
    PROTO["app/proto/proto_task.c<br/>/UART1/ RX circ buf + TX polled"] --> IO
    ENC["drivers/enc28j60/enc28j60.c<br/>/SPI2/ CS 0 (PB12)"] --> IO
    W25Q["drivers/w25q/w25q.c<br/>/SPI2/ CS 1 (PB1)"] --> IO
    SENS["app/sensor/sensor_task.c<br/>/I2C1/ (PB8/PB9)"] --> IO
    HOOKS["rtos_hooks.c / port_misc.c"] --> PANIC["io_panic_puts()"]
```

---

## 3. FreeRTOS as the Backbone

- **Pre-scheduler boot fallback:** `io_core.c`, `io_uart.c`, and `io_mode_zero_copy.c` check `xTaskGetSchedulerState() == taskSCHEDULER_RUNNING`. Before the scheduler starts (`BASEPRI` masks IRQs 5..15), `io_open()` skips `vTaskSuspendAll()`, UART TX runs polled, and zero-copy lock checks succeed as a single thread.
- **Race-free singleton open:** `io_open()` wraps first-time hardware initialization in `vTaskSuspendAll()` / `xTaskResumeAll()`.
- **Task synchronization & IPC primitives:**
  - `/UART1/` RX: `StaticSemaphore_t` binary semaphore given from `USART1_IRQHandler` (`xSemaphoreGiveFromISR` + `portYIELD_FROM_ISR`).
  - `/UART2/` TX: `StaticQueue_t` (`512 x 1 B`) drained by `USART2_IRQHandler` (`xQueueReceiveFromISR`).
  - `/SPI2/` Bus Lock: `StaticSemaphore_t` **Mutex** (`xSemaphoreCreateMutexStatic`) providing **priority inheritance** when low-priority `storage` (`prio 1`, W25Q) and high-priority `enc_rx` (`prio 5`) / `tcpip` (`prio 4`, ENC28J60) contend for `/SPI2/`.
  - Critical sections (`taskENTER_CRITICAL`/`EXIT_CRITICAL`) protect `USART->CR1` updates shared with ISRs, `io_stats_t` snapshots, and `io_cb_clear()`.

---

## Substack Code-Level Deep-Dive Angles
- **Zero-cost X-macro board table:** How `static uint8_t tx_##id[txr]` with `txr = 0` lets polled peripherals pay 0 bytes of buffer RAM while keeping one uniform table.
- **Why SPI uses registers instead of `HAL_SPI_TransmitReceive`, while I2C uses HAL + bit-banged 9-pulse recovery:** Practical trade-off between microsecond register overhead and complex I2C state-machine hardware.
- **Mutex vs. Binary Semaphore in `io_mode_zero_copy.c`:** Why SPI/I2C need a mutex (priority inheritance) while UART zero-copy *must* use a binary semaphore (ISRs cannot give FreeRTOS mutexes).
