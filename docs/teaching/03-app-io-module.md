# 03 — Walkthrough: The Peripheral IO Layer (`app/io/`)

## Session Goal
Train developers on **how every UART, SPI, and I2C peripheral is accessed through one unified, FreeRTOS+IO-inspired API** (`io_open`, `io_read`, `io_write`, `io_ioctl`), how the X-macro board table allocates static memory without waste, how the four transfer modes work under the hood, and how shared buses (`/SPI2/`) are safely arbitrated across tasks.

---

## 1. Files to Open During the Walkthrough

| Layer | File(s) | Host-Tested |
|---|---|---|
| Public API | [io.h](../../app/io/io.h) | — |
| Driver & Board Internals | [io_driver.h](../../app/io/io_driver.h), [io_mode.h](../../app/io/io_mode.h) | — |
| Core Dispatch & Validation | [io_core.c](../../app/io/io_core.c) | Yes (`test_io`) |
| Transfer Modes | [io_mode_polled.c](../../app/io/io_mode_polled.c), [io_mode_circ_buf.c](../../app/io/io_mode_circ_buf.c), [io_mode_char_queue.c](../../app/io/io_mode_char_queue.c), [io_mode_zero_copy.c](../../app/io/io_mode_zero_copy.c) | Yes (`test_io`) |
| STM32F4 Hardware Drivers | [io_stm32f4.h](../../app/io/io_stm32f4.h), [io_uart.c](../../app/io/io_uart.c), [io_spi.c](../../app/io/io_spi.c), [io_i2c.c](../../app/io/io_i2c.c) | Compiled only |
| Board Table | [io_board.h](../../app/io/io_board.h), [io_board_f411.h](../../app/io/io_board_f411.h), [io_board.c](../../app/io/io_board.c) | — |
| Reference & Tests | [docs/io-layer.md](../io-layer.md), [tests/test_io.c](../../tests/test_io.c), [app/demos/plusio_demo.c](../../app/demos/plusio_demo.c) | 394 checks |

---

## 2. Layered Architecture

```mermaid
flowchart TB
    APP["App & Device Drivers<br/>log.c, proto_task.c, enc28j60.c, w25q.c, sensor_task.c"]
    API["io.h Public API<br/>io_open() / io_read() / io_write() / io_ioctl()"]
    CORE["io_core.c<br/>Path lookup, ioctl validation, mode transitions, stats"]
    MODES["Transfer Modes (io_mode_*.c)<br/>Polled | Circular Buffer | Char Queue | Zero Copy"]
    DRV["STM32F4 Drivers (io_driver_t)<br/>io_uart.c | io_spi.c | io_i2c.c"]
    TBL["Board Table<br/>io_board_f411.h + io_board.c"]
    HW["STM32F4 HAL (init) + Direct Register Access (data path)"]

    APP --> API --> CORE
    CORE --> MODES
    CORE --> DRV
    DRV --> MODES
    DRV --> TBL
    DRV --> HW
```

### Key Design Rules to Emphasize
1. **No `malloc` anywhere:** Every control block (`io_peripheral_t`), buffer, queue, and semaphore is statically allocated at compile time.
2. **One control block per peripheral:** Calling `io_open("/SPI2/", 0U)` from two different tasks returns the **exact same** `io_handle_t`. First open initializes hardware (`vTaskSuspendAll()` prevents race conditions); subsequent opens simply return the handle.
3. **Short counts & diagnostics:** `io_read()` / `io_write()` return the byte count actually transferred. Callers inspect `IO_IOCTL_GET_LAST_STATUS` for the exact `io_status_t` reason and `IO_IOCTL_GET_STATS` for byte/overrun/error/timeout counters.
4. **Never callable from an ISR.**

---

## 3. The X-Macro Board Table (`io_board_f411.h` + `io_board.c`)

Show trainees how adding or changing a peripheral works in **one place** without touching driver code:

| Path | HW / Pins | IRQ Prio | Default Speed | TX Mode | RX Mode | Timeouts TX/RX | Static Reserve TX/RX |
|---|---|---|---|---|---|---|---|
| `/UART1/` | USART1 (`PA9`/`PA10`) | 5 | 115200 8N1 | Polled | Circular buffer (512) | 100 / 1000 ms | 0 / 512 B |
| `/UART2/` | USART2 (`PA2`/`PA3`, ST-LINK VCP) | 7 | 115200 8N1 | Char queue (512) | Polled | 1000 / 100 ms | 512 / 64 B |
| `/SPI2/` | SPI2 (`PB13`/`PB14`/`PB15`), CS0=`PB12` (ENC28J60), CS1=`PB1` (W25Q) | — | 12.5 MHz, Mode 0 | Zero copy (bus mutex) | Polled | 50 / 50 ms | 0 / 0 |
| `/I2C1/` | I2C1 (`PB8`/`PB9`) | — | 100 kHz | Polled | Polled | 100 / 100 ms | 0 / 0 |

Walk through [io_board.c](../../app/io/io_board.c) lines 13–43:
- `IO_BOARD_DEVICES(X)` is expanded three times with different `X(...)` macros:
  1. `IO_HW_DEF`: builds `static const io_*_hw_t hw_<id>` (const pin/clock/IRQ config in Flash).
  2. `IO_BUF_DEF`: allocates `priv_<id>` (HAL handle), `tx_<id>[txr]`, `rx_<id>[rxr]`, and `io_cq_t`/`io_cb_t` structs **only when `txr != 0` or `rxr != 0`** (using GNU zero-length arrays so polled peripherals pay 0 bytes!).
  3. `IO_DESC_DEF`: builds the `const io_desc_t devices[]` table paired with `static io_peripheral_t ctl[]`.

---

## 4. The Four Transfer Modes (`io_mode_*.c`)

| Mode | Supported On | Backing Primitive | Blocking / Wakeup Behavior | Used By |
|---|---|---|---|---|
| **Polled** (`io_mode_polled.c`) | All TX/RX | `io_polled_wait()` checking hardware flag vs `io_port_ms()` | Busy-waits up to timeout; works **before the scheduler starts** | `/UART1/` TX, `/UART2/` RX, `/I2C1/`, `/SPI2/` byte loops |
| **Circular Buffer** (`io_mode_circ_buf.c`) | UART RX only | Power-of-2 ring buffer ($\ge 16$ B) + static binary semaphore | **SPSC lock-free** (`head` written by ISR, `tail` by task). `io_cb_read()` wakes as soon as $\ge 1$ byte arrives | `/UART1/` RX (`proto_task`) |
| **Character Queue** (`io_mode_char_queue.c`) | UART TX & RX | Static FreeRTOS `QueueHandle_t` of 1-byte items | TX: copies bytes & kicks `TXEIE`; sleeps only if queue full. RX: waits for `len` bytes or timeout | `/UART2/` TX (`log_task`) |
| **Zero Copy** (`io_mode_zero_copy.c`) | All TX | **SPI/I2C:** FreeRTOS Mutex (priority inheritance)<br/>**UART:** Binary Semaphore (ISR-released) | Caller must hold write mutex (`IO_IOCTL_OBTAIN_WRITE_MUTEX`), else `IO_ERR_NOT_OWNER` | `/SPI2/` (ENC28J60 & W25Q bus arbitration) |

### Key Mode Subtleties to Point Out in Code
1. **Free-running indices in `io_mode_circ_buf.c`:** `head` and `tail` are `uint32_t` that increment forever and wrap modulo $2^{32}$. Masking with `size - 1U` uses **all** `size` bytes (full when `(uint32_t)(head - tail) >= size`) with no wasted sentinel slot!
2. **Pre-scheduler UART safety (`io_uart.c` line 154):** Before `vTaskStartScheduler()` runs, FreeRTOS keeps `BASEPRI` raised (masking priorities 5..15), so UART TXE interrupts cannot fire. `uart_write()` checks `xTaskGetSchedulerState() != taskSCHEDULER_RUNNING` and automatically falls back to `write_polled()`. That is why `main.c` can print the boot banner and early logs via `/UART2/` before the scheduler starts.
3. **Mode change safety (`io_core.c` `set_mode`):** Refused with `IO_ERR_STATE` if the TX write mutex is currently held. Otherwise switches direction to `IO_MODE_POLLED`, calls `drv->mode_changed()` to disable that direction's IRQ, re-initializes the buffer/queue, and re-enables the IRQ.
4. **UART Zero Copy vs SPI/I2C Zero Copy (`io_mode_zero_copy.c`):**
   - For **SPI/I2C** (`isr_release == false`), `io_zc_init` creates a true FreeRTOS **mutex** (giving priority inheritance across tasks) released by the owning task.
   - For **UART** (`isr_release == true`), a FreeRTOS mutex cannot be given from an ISR, so `io_zc_init` creates a **binary semaphore** pre-given once; `uart_write` calls `io_zc_pass_to_isr(&p->zc)` (`holder = NULL`) and `uart_isr` calls `io_zc_release_from_isr()` after the last byte!

---

## 5. STM32F4 Driver Highlights (`io_uart.c`, `io_spi.c`, `io_i2c.c`)

1. **`io_core.c` Upfront Validation (`io_ioctl_check`):**
   - Every `io_ioctl()` validates peripheral type, parameter range (`IO_UART_BAUD_MIN..MAX`, `IO_IRQ_PRIO_MIN=5..15`, `IO_SPI_HZ_MIN..MAX`, `IO_I2C_ADDR_MIN..MAX`), and non-NULL pointers **before** calling the driver.
2. **Shared `/SPI2/` Pattern (`io_spi.c`):**
   - Both `enc28j60.c` (`tcpip` / `enc_rx` threads) and `w25q.c` (`storage` task) share `/SPI2/`:
     ```c
     io_ioctl(spi, IO_IOCTL_OBTAIN_WRITE_MUTEX, IO_VAL(50));
     io_ioctl(spi, IO_IOCTL_SPI_SELECT, IO_VAL(IO_SPI2_CS_W25Q));
     io_write(spi, cmd, 4);
     io_read(spi, buf, n);
     io_ioctl(spi, IO_IOCTL_SPI_DESELECT, NULL);      // waits SPI_SR_BSY before CS high!
     io_ioctl(spi, IO_IOCTL_RELEASE_WRITE_MUTEX, NULL);
     ```
   - Safety net: if a caller forgets to deselect before `IO_IOCTL_RELEASE_WRITE_MUTEX`, `spi_ioctl` automatically calls `deselect(p)` first!
   - Why register access on SPI data path? `HAL_SPI_TransmitReceive` has high per-byte overhead for 1–2 byte ENC28J60 register ops, so `io_spi.c` uses `HAL_SPI_Init()` for setup and direct `SR`/`DR` register polling for transfers.
3. **I2C Bus Recovery (`io_i2c.c` `bus_recover`):**
   - If a slave holds `SDA` low after a reset/timeout (`HAL_BUSY` / `BERR` / `ARLO`), `bus_recover()` switches `SCL`/`SDA` to open-drain GPIO, clocks up to 9 `SCL` pulses until `SDA` releases, generates a `STOP` condition, restores alternate-function pins, and re-initializes I2C.
4. **Panic Output (`io_panic_puts` in `io_uart.c`):**
   - Used in `rtos_hooks.c` and `lwip_port_assert()`: clears `USART_CR1_TXEIE` on `IO_BOARD_CONSOLE_UART` (`USART2`) and busy-waits `DR` directly, bypassing FreeRTOS and the IO layer completely.

---

## 6. Host Test Demo (`tests/test_io.c`)

Show trainees how `io_core.c` and all four `io_mode_*.c` files compile and run on the host using [tests/stubs/freertos_stub.c](../../tests/stubs/freertos_stub.c):
- Single-threaded FreeRTOS stub simulates tick progression, task switching (`current_task`), and ISR hooks (`hook` callbacks invoked inside `xQueueSend` / `xSemaphoreTake`).
- `make test` runs `test_io` (394 checks) covering paths, open-once, every `ioctl` check, mutex ownership, ISR handoff, 32-bit index wrap on circular buffer, char queue kick/drain, and polled tick wraparound.
