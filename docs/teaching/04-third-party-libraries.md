# 04 — Walkthrough: Third-Party Libraries (`third_party/`)

## Session Goal
Give developers a clear map of **every third-party library vendored in `third_party/`**, why it was chosen, where its configuration lives, how it is compiled in `Makefile`, and the key rules/gotchas when working with them.

---

## 1. Golden Rule of `third_party/`

Open [third_party/README.md](../../third_party/README.md) and [Makefile](../../Makefile) and highlight this rule first:
> **Files inside `third_party/` are copied unmodified from upstream releases (with their original licenses). Project changes and configurations NEVER go inside `third_party/`.**

Instead, every library's configuration header lives in our own folders:

| Library (`third_party/...`) | Version | License | Where Our Config & Port Live |
|---|---|---|---|
| `cmsis/` | CMSIS-Core 5.1 (`core_cm4` V5.0.8), Device 2.6.8 | Apache-2.0 | [bsp/system_stm32f4xx.c](../../bsp/system_stm32f4xx.c), [bsp/startup_stm32f411retx.s](../../bsp/startup_stm32f411retx.s) |
| `stm32f4xx_hal/` | 1.8.1 (subset) | BSD-3-Clause | [bsp/stm32f4xx_hal_conf.h](../../bsp/stm32f4xx_hal_conf.h), [bsp/hal_timebase_tim.c](../../bsp/hal_timebase_tim.c) |
| `freertos/` | FreeRTOS-Kernel V11.1.0 | MIT | [app/FreeRTOSConfig.h](../../app/FreeRTOSConfig.h), [app/rtos_hooks.c](../../app/rtos_hooks.c) |
| `lwip/` | lwIP 2.2.0 (`src/` + `contrib/ports/freertos/`) | BSD-3-Clause | [middleware/lwip_port/lwipopts.h](../../middleware/lwip_port/lwipopts.h), [arch/cc.h](../../middleware/lwip_port/arch/cc.h), [ethernetif_enc28j60.c](../../middleware/lwip_port/ethernetif_enc28j60.c) |
| `fatfs/` | FatFs R0.16 | FatFs (BSD-style, 1 clause) | [middleware/fatfs_port/ffconf.h](../../middleware/fatfs_port/ffconf.h), [middleware/fatfs_port/diskio.c](../../middleware/fatfs_port/diskio.c) |
| `coreMQTT/` | v2.3.1+ (main snapshot) | MIT | [app/mqtt/core_mqtt_config.h](../../app/mqtt/core_mqtt_config.h), [app/mqtt/mqtt_transport_lwip.c](../../app/mqtt/mqtt_transport_lwip.c) |

---

## 2. Component-by-Component Walkthrough

### 2.1 CMSIS (`third_party/cmsis/`)
- **What it provides:** ARM Cortex-M4 core definitions (`core_cm4.h`, NVIC, `SysTick`, `SCB`, `BASEPRI` intrinsics) and ST's STM32F411xE peripheral register map (`USART_TypeDef`, `SPI_TypeDef`, `I2C_TypeDef`, `GPIO_TypeDef`).
- **How we use it:** Direct register access in `app/io/io_uart.c` and `io_spi.c`, and interrupt/system definitions in `bsp/`.

### 2.2 STM32F4 HAL (`third_party/stm32f4xx_hal/`)
- **What it provides:** Only the subset of HAL modules listed in `HAL_MODULES` in `Makefile` (`hal`, `cortex`, `rcc`, `gpio`, `dma`, `exti`, `flash`, `pwr`, `uart`, `tim`, `spi`, `i2c`).
- **Config ([bsp/stm32f4xx_hal_conf.h](../../bsp/stm32f4xx_hal_conf.h)):** Enables only the modules actually needed (`HAL_I2C_MODULE_ENABLED`, `HAL_SPI_MODULE_ENABLED`, `HAL_TIM_MODULE_ENABLED`, `HAL_UART_MODULE_ENABLED`, etc.).
- **Important architectural detail ([bsp/hal_timebase_tim.c](../../bsp/hal_timebase_tim.c)):**
  - FreeRTOS owns `SysTick` (`xPortSysTickHandler`).
  - Therefore, HAL's 1 ms `HAL_GetTick()` timebase uses **`TIM11`** at NVIC priority **`15`** (`TICK_INT_PRIORITY = 15U`), keeping `SysTick` conflict-free.
  - *Gotcha from `main.c`:* Once any FreeRTOS API (`log_init()`) raises `BASEPRI` before `vTaskStartScheduler()`, `TIM11` (priority 15) is masked—so **never call `HAL_Delay()` or `HAL_GetTick()` timeouts in `main()` before `vTaskStartScheduler()`!**

### 2.3 FreeRTOS-Kernel (`third_party/freertos/`)
- **Port:** `portable/GCC/ARM_CM4F/port.c` (hardware FPU context save/restore on Cortex-M4F).
- **Config highlights ([app/FreeRTOSConfig.h](../../app/FreeRTOSConfig.h)):**
  - `configTICK_RATE_HZ = 1000U` (1 ms tick), `configMAX_PRIORITIES = 7` (0..6; timer task at 6).
  - **Static + Dynamic coexistence:** `configSUPPORT_STATIC_ALLOCATION = 1` + `configKERNEL_PROVIDED_STATIC_MEMORY = 1` (all gateway tasks, queues, timers, and IO objects are static) alongside `configSUPPORT_DYNAMIC_ALLOCATION = 1` with **`heap_4.c`** (`configTOTAL_HEAP_SIZE = 16 KB`). Why? Because lwIP's FreeRTOS `sys_arch.c` dynamically creates the `tcpip` thread, mailboxes, and netconn semaphores via `xTaskCreate`/`xQueueCreate`.
  - **Interrupt priority boundary:** STM32F4 implements 4 priority bits (`0..15`, lower number = higher priority). `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY = 5`. Any ISR calling `*FromISR()` (USART1 prio 5, EXTI4 prio 6, USART2 prio 7) **must** stay in `5..15`.
  - `configENABLE_BACKWARD_COMPATIBILITY = 1`: Required because lwIP 2.2.0's `contrib/ports/freertos/sys_arch.c` still references `portTICK_RATE_MS`.
  - `configCHECK_FOR_STACK_OVERFLOW = 2` and `configUSE_MALLOC_FAILED_HOOK = 1` (hooks in `app/rtos_hooks.c` print via `io_panic_puts`).

### 2.4 FatFs (`third_party/fatfs/`)
- **What it provides:** Generic FAT filesystem (`ff.c`, `ff.h`) mounted on the W25Q SPI NOR flash via [middleware/fatfs_port/diskio.c](../../middleware/fatfs_port/diskio.c).
- **Important include-path trick ([third_party/README.md](../../third_party/README.md)):**
  - `third_party/fatfs/source/` deliberately **does not contain** `ffconf.h` or `diskio.c`. Because `ff.c` uses `#include "ffconf.h"`, an `ffconf.h` next to `ff.h` would be picked before `-Imiddleware/fatfs_port`. Keeping them only in `middleware/fatfs_port/` keeps `third_party/fatfs/` clean.
- **Key settings ([middleware/fatfs_port/ffconf.h](../../middleware/fatfs_port/ffconf.h)):**
  - `FF_MIN_SS = FF_MAX_SS = 4096` (matches W25Q 4 KB erase sector!).
  - `FF_FS_TINY = 1` (files share the 4 KB sector window inside the `FATFS` volume struct instead of each `FIL` allocating 4 KB).
  - `FF_USE_MKFS = 1` (formats a blank W25Q chip on first boot), `FF_FS_NORTC = 1`, `FF_FS_REENTRANT = 0` (only `storage_task` accesses FatFs).

### 2.5 coreMQTT (`third_party/coreMQTT/`)
- **When it is built:** Only when building `make DEMO=mqtt` (`SRC_DEMO_3P` in `Makefile`). `DEMO=none` links zero bytes of coreMQTT!
- **Why `-DNDEBUG` is set only for `coreMQTT` in `Makefile` (line 265):**
  - coreMQTT uses standard `<assert.h>` `assert()` for parameter checks. Without `-DNDEBUG`, newlib's `__assert_func` pulls `fprintf`/`stdio` bloat into the flash image. With `-DNDEBUG`, `assert()` compiles out while API functions still cleanly return error codes.
- **Transport decoupling:** coreMQTT does not know about lwIP or sockets—it takes a `TransportInterface_t` (`send`/`recv`) implemented in [app/mqtt/mqtt_transport_lwip.c](../../app/mqtt/mqtt_transport_lwip.c) over `netconn`.

### 2.6 lwIP (`third_party/lwip/`)
- Covered in depth in [05-lwip-architecture.md](05-lwip-architecture.md).

---

## 3. Quick Checkpoints for Trainees

1. *Where do you look to check the exact version and license of a vendored library?* $\rightarrow$ [third_party/README.md](../../third_party/README.md).
2. *Why does the firmware enable `heap_4` if all our own tasks and queues are static?* $\rightarrow$ To serve lwIP's `sys_arch.c` (mailboxes, semaphores, `tcpip` thread), monitored at runtime via `heap_free` / `heap_min` in `GET /status`.
3. *If you want to change FatFs sector size or enable long file names, which file do you edit?* $\rightarrow$ `middleware/fatfs_port/ffconf.h`, never `third_party/fatfs/`.
