# 22 — Porting Eco-Connect to the NUCLEO-F767ZI (plan)

| | |
|---|---|
| Owner | Vamsi |
| Logged | 2026-12-26 |
| Scope | what changes, file by file, to run this firmware on a NUCLEO-F767ZI, first with the ENC28J60, then with the chip's own Ethernet MAC |
| Reader | you, and later mentees who do the port as a project |
| Status | **plan only**. No F767 code exists in this repo yet. Facts are marked **[checked]** (with the source) or **[to check]** (from memory or general knowledge; confirm before you rely on it) |

---

## 1. Why this port is worth doing (and worth a chapter)

- It **proves the architecture**. If the BSP, the IO board table and the network interface are the only things that change, the design held. If `app/http/` needs edits, it did not.
- It adds **on-chip Ethernet** (MAC with DMA plus an external PHY), which is how real products do it. The ENC28J60 is a teaching chip.
- It adds the **Cortex-M7** topics the F411 cannot teach: caches, tightly coupled memory, cache coherency with DMA, the MPU.
- The F767 has a **hardware random number generator** **[checked: Zephyr's board file enables `&rng`]**, which TLS needs and the F411 lacks (see the "F411 has no TRNG" comments in [app/mbedtls/crypto_config.h](../../app/mbedtls/crypto_config.h) and [app/ota/ota_auth_psa.c](../../app/ota/ota_auth_psa.c)).

---

## 2. The two boards side by side

| | NUCLEO-F411RE (today) | NUCLEO-F767ZI |
|---|---|---|
| Core | Cortex-M4F, single-precision FPU | Cortex-M7, double-precision FPU **[to check: RM0410]** |
| Max clock | 100 MHz | 216 MHz |
| Flash / RAM | 512 KB / 128 KB | 2 MB / 512 KB **[checked: UM1974 product table]** |
| Caches | none (an ART flash accelerator) | L1 instruction and data cache **[to check: 16 KB each, RM0410]** |
| Ethernet | none on chip; ENC28J60 on SPI | MAC on chip + **LAN8742A PHY over RMII** on the board **[checked: UM1974 section 7.11]** |
| Board form | Nucleo-64, Arduino Uno headers | Nucleo-144, ST Zio headers (Arduino Uno compatible part) + morpho |
| Console | USART2 PA2/PA3 on the ST-LINK VCP | **USART3 PD8/PD9** on the ST-LINK VCP **[checked: Zephyr `nucleo_f767zi.dts`, `zephyr,console = &usart3`, `usart3_tx_pd8 usart3_rx_pd9`]** |
| User LEDs | LD2 PA5 | **LD1 PB0 green, LD2 PB7 blue, LD3 PB14 red** **[checked: Zephyr dts]** |
| User button | B1 PC13, active low | B1 PC13; **polarity: sources disagree** (Zephyr's dts says `GPIO_ACTIVE_LOW`, a community wiki said active high). **Measure it**: print the pin with the button up and down. |
| HSE | 8 MHz from ST-LINK MCO, bypass | 8 MHz from ST-LINK MCO, bypass **[checked: Zephyr dts `hse-bypass`, 8 MHz "STLink 8MHz clock"]** |

---

## 3. Pin conflicts: why the F411 pin plan cannot be copied

The LAN8742A PHY is wired to these pins on the F767 board **[checked: Zephyr dts `&mac` pinctrl; UM1974 section 7.11]**:

| RMII signal | Pin | F411 firmware uses that pin for |
|---|---|---|
| REF_CLK | PA1 | — |
| MDIO | PA2 | console TX (USART2) |
| CRS_DV | PA7 | — (but it is Arduino D11, the usual SPI MOSI) |
| MDC | PC1 | — |
| RXD0 | **PC4** | **ENC28J60 INT** |
| RXD1 | **PC5** | **ENC28J60 RST** |
| TX_EN | PG11 | — |
| TXD0 | PG13 | — |
| TXD1 | **PB13** | **SPI2 SCK** (ENC28J60 + W25Q) |

PC4 and PC5 are driven by the PHY. Even in phase 1, when we do not use the on-chip Ethernet, the PHY is on the board and drives them. **The ENC28J60's INT and RST must move.** SPI2 on PB13 must move too. Also:

- **PA9/PA10** (the F411's USART1 protocol link) belong to the USB OTG FS connector on the Nucleo-144 **[to check: UM1974, USB OTG FS section; Zephyr uses PA11/PA12 for USB data]**. Move the protocol link.
- **PB14** is LD3 (red LED). Do not use it as SPI2 MISO.

### Proposed pin plan for the F767

| Function | F411 today | F767 proposal | Status |
|---|---|---|---|
| Console | USART2 PA2/PA3 | **USART3 PD8/PD9** (VCP) | [checked] |
| Protocol link | USART1 PA9/PA10 | **USART6 PG14 TX / PG9 RX = Zio D1 / D0** | [checked: Zephyr `arduino_r3_connector.dtsi` D0 = PG9, D1 = PG14; `&usart6` pinctrl] |
| I2C sensor | I2C1 PB8/PB9 (D15/D14) | **I2C1 PB8/PB9 (D15/D14)**, unchanged | [checked: Zephyr dts] |
| SPI for ENC28J60 + W25Q | SPI2 PB13/14/15 | **SPI1 PA5 SCK / PA6 MISO / PB5 MOSI** (not PA7: that is CRS_DV) | [checked: Zephyr dts warning: "PA7 will conflict on selection of SPI_1 and ETH... PB5 ... can be used for the SPI_1 MOSI signal"] |
| ENC28J60 CS | PB12 | **PD14 (D10)** | [checked: D10 = PD14 in the Zephyr header map] |
| W25Q CS | PB1 | a free Zio pin, e.g. **PF12 (D8)** | [to check: free on your board] |
| ENC28J60 INT | PC4 (EXTI4) | e.g. **PF13 (D7)**, EXTI13 | [to check] |
| ENC28J60 RST | PC5 | e.g. **PF15 (D2)** | [to check] |
| LED | PA5 | **PB0 (LD1)** | [checked] |

**Rule for the EXTI line:** each EXTI line number serves one pin number across all ports. PF13 uses EXTI13, which is shared in the NVIC with lines 10-15 (`EXTI15_10_IRQn`). B1 on PC13 is also EXTI13. If you ever put the button on an interrupt, pick another pin for ENC INT.

---

## 4. Strategy: change one thing at a time

**Phase 1: new board, same network chip.** Port the BSP and the IO layer, keep the ENC28J60 on SPI1. When `curl http://<ip>/temp` works on the F767, the BSP port is proven, and no new Ethernet driver is involved yet.

**Phase 2: on-chip Ethernet.** Write a second lwIP network interface for the STM32 ETH MAC + LAN8742A and select it at build time. The ENC28J60 build stays available.

Proposed build switches (same idea as today's `DEMO=`):

```sh
make BOARD=f411                       # today's firmware (default)
make BOARD=f767 NETIF=enc28j60        # phase 1
make BOARD=f767 NETIF=stm32eth        # phase 2
```

Proposed layout:

```
bsp/f411/   startup, linker script, system_*.c, hal_conf, clock.c, board.c, it.c   (moved from bsp/)
bsp/f767/   the same set for the F767
bsp/        board-neutral headers: board.h API, clock.h, iwdg.h (one API, two implementations)
app/io/io_board_f767.h                 pin table for the F767
app/io/io_stm32f7.h                    HAL include + hw structs for F7
middleware/lwip_port/ethernetif_stm32eth.c   phase 2
third_party/stm32f7xx_hal/, third_party/cmsis/Device/ST/STM32F7xx/   vendored, unmodified
```

---

## 5. What changes, file by file

### 5.1 Build

| Item | F411 | F767 |
|---|---|---|
| CPU flags ([Makefile:35](../../Makefile#L35)) | `-mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard` | `-mcpu=cortex-m7 -mfpu=fpv5-d16 -mfloat-abi=hard` **[to check: double-precision FPU → `fpv5-d16`]** |
| Device define ([Makefile:37](../../Makefile#L37)) | `-DSTM32F411xE` | `-DSTM32F767xx` |
| Linker script | `STM32F411RETX_FLASH.ld` | an F767 script: FLASH 2048K at `0x08000000`, RAM 512K at `0x20000000` **[to check: ST's template; the first 128 KB of that RAM is DTCM]** |
| FreeRTOS port ([Makefile:129](../../Makefile#L129)) | `portable/GCC/ARM_CM4F` | `portable/GCC/ARM_CM7/r0p1` **only** if the chip is revision r0p1, otherwise `ARM_CM4F` **[to check: the ReadMe in upstream FreeRTOS `portable/GCC/ARM_CM7/`; only `ARM_CM4F` is vendored here]**. Read the revision at run time from `SCB->CPUID` and print it at boot. |

### 5.2 BSP

| File today | F767 change | Teaching point |
|---|---|---|
| [startup_stm32f411retx.s](../../bsp/startup_stm32f411retx.s) | ST's `startup_stm32f767xx.s`; a different vector table (more interrupts, ETH among them) | note 18, section 2: the handler names must match |
| [system_stm32f4xx.c](../../bsp/system_stm32f4xx.c) | `system_stm32f7xx.c` | the FPU enable is the same CPACR write |
| [stm32f4xx_hal_conf.h](../../bsp/stm32f4xx_hal_conf.h) | `stm32f7xx_hal_conf.h`. **Set `HSE_VALUE` to 8 MHz again**: the same 25 MHz default trap is in ST's F7 template **[to check]** | note 18, section 4.4 |
| [clock.c](../../bsp/clock.c) | 216 MHz: HSE 8 / M 4 = 2 MHz, × N 216 = 432 MHz VCO, / P 2 = **216 MHz**, / Q 9 = 48 MHz. APB1 /4 = 54 MHz, APB2 /2 = 108 MHz **[checked: Zephyr dts `div-m 4, mul-n 216, div-p 2, div-q 9, apb1-prescaler 4, apb2-prescaler 2`]**. Needs **over-drive mode** and **7 flash wait states** **[to check: RM0410 flash table]**. HSI fallback: 16 / M 8 = 2 MHz, same N and P. | the same method as the F411, with one more step (over-drive) |
| [hal_timebase_tim.c](../../bsp/hal_timebase_tim.c) | keep TIM11 if it exists on the F767 and its IRQ name is the same **[to check in the F7 CMSIS header]**. The "2 × PCLK" rule gives 216 MHz here (APB2 /2) | the code already reads the live bus clock, so the prescaler adapts |
| [iwdg.c](../../bsp/iwdg.c) | the same keys and registers; the F7 IWDG also has a window register (leave it at its reset value) **[to check]** | |
| [board.c](../../bsp/board.c), [board.h](../../bsp/board.h) | LEDs and pins from section 3; the button polarity measured; `board_mac_address()` unchanged if `HAL_GetUIDw0..2` exist in the F7 HAL **[to check]** | |
| `board_delay_busy_ms()` | on Cortex-M7, the DWT may need unlocking first: `DWT->LAR = 0xC5ACCE55`. Reports disagree: an stm32duino issue says it is needed on the F7; a Keil forum post says it changed nothing. **Test it**: if `CYCCNT` does not count, this function never returns and the board hangs before the scheduler starts. | a hang with no error message: the hardest kind to find. Print `CYCCNT` twice at boot. |
| [stm32f4xx_it.c](../../bsp/stm32f4xx_it.c) | `stm32f7xx_it.c`; the ENC INT handler moves to the EXTI line of the new pin | |

### 5.3 IO layer

| File | Change | Why |
|---|---|---|
| [io_board.h](../../app/io/io_board.h) | add `#elif defined(STM32F767xx)` → `io_board_f767.h` | the selection already exists, [io_board.h:10-12](../../app/io/io_board.h#L10-L12) |
| new `io_board_f767.h` | the pin table of section 3 | |
| [io_stm32f4.h](../../app/io/io_stm32f4.h) | an `io_stm32f7.h` twin | |
| [io_uart.c](../../app/io/io_uart.c) | **register-level changes.** The F411 USART has `SR` and `DR` ([io_uart.c:63-73, 140, 178-185, 258-290](../../app/io/io_uart.c#L63-L73)). The F7 USART has `ISR`, `RDR`, `TDR`, and error flags are cleared through `ICR`, not by reading `SR` then `DR` **[to check: RM0410 USART chapter]**. | the one driver that touches registers directly |
| [io_i2c.c](../../app/io/io_i2c.c) | the F4 HAL fields `Init.ClockSpeed` and `Init.DutyCycle` ([io_i2c.c:60-61](../../app/io/io_i2c.c#L60-L61)) do not exist on the F7; it uses one `Init.Timing` register value, computed for the I2C kernel clock and the bus speed (ST's I2C timing tool or CubeMX) **[to check]** | a different I2C peripheral design |
| [io_spi.c](../../app/io/io_spi.c) | SPI1 is on APB2 (108 MHz): prescaler /8 gives 13.5 MHz, under the ENC28J60's 20 MHz. The bus-clock function ([io_spi.c:55](../../app/io/io_spi.c#L55)) already picks PCLK1 or PCLK2 by instance. The F7 SPI has a receive FIFO; for 8-bit transfers the HAL sets the FIFO threshold **[to check]** | |

### 5.4 Everything else that names the F4

From `grep -l "STM32F411\|stm32f4xx"` over `app/`, `middleware/`, `drivers/`, `bsp/`:

| File | Change |
|---|---|
| [app/FreeRTOSConfig.h](../../app/FreeRTOSConfig.h) | `configPRIO_BITS` stays 4 **[to check: F7 NVIC priority bits]**; check the include of the device header |
| [middleware/lwip_port/arch/cc.h](../../middleware/lwip_port/arch/cc.h), [port_misc.c](../../middleware/lwip_port/port_misc.c), [lwipopts.h](../../middleware/lwip_port/lwipopts.h) | replace the direct `stm32f4xx_hal.h` include with a board-neutral header |
| [app/mbedtls/crypto_config.h](../../app/mbedtls/crypto_config.h), [app/ota/ota_auth_psa.c](../../app/ota/ota_auth_psa.c) | on the F767, wire the RNG as the entropy source when TLS arrives; signature verification alone needs no RNG |

### 5.5 What does not change

Everything pure C: `app/json/`, `app/proto/serial_protocol.c`, `app/registry/`, `app/http/http_router.c` and `http_response.c`, `app/core/gateway_fsm.c` and `sup_window.h`, the OTA message and signature code. **All 10 host test suites (1053 checks on 2026-12-26) run unchanged.** Show mentees this list first. It is the payoff of keeping the HAL out of the application code.

---

## 6. Phase 2: the on-chip Ethernet, and the Cortex-M7 topics it brings

1. **A new lwIP netif driver** (`ethernetif_stm32eth.c`): the ETH MAC moves frames by DMA through rings of descriptors in RAM. The PHY (LAN8742A) is configured and polled over MDIO/MDC for link state.
2. **Caches and DMA.** With the D-cache on, the CPU may read a stale cached copy of a buffer the DMA just wrote, or the DMA may send bytes the CPU has not yet written back from the cache. The usual answer: put descriptors and packet buffers in a region the MPU marks non-cacheable, or clean and invalidate the cache around each transfer. ST's application note **AN4839** ("Level 1 cache on STM32F7 Series and STM32H7 Series") covers this. **[to check: AN4839 title and contents]**
3. **Where the buffers live.** DTCM is fast for the CPU. Whether the Ethernet DMA can reach DTCM on the F7 must be checked in RM0410's bus matrix figure before you place DMA buffers there. **[to check]**
4. **Bring-up order:** link LED on the RJ45 → `ping` → `curl /temp` → the slow-client test from note 21.

---

## 7. Step-by-step plan with a check after each step

| # | Step | Done when |
|---|---|---|
| 1 | F767 startup, linker script, `system_stm32f7xx.c`, HAL conf; blink LD1 from `main()` in a loop (no RTOS) | LD1 blinks at the expected rate |
| 2 | `clock.c` at 216 MHz with over-drive and 7 wait states | `SYSCLK=216000000 src=HSE` on the USART3 console |
| 3 | `board_delay_busy_ms()` with the DWT check | `CYCCNT` printed twice at boot shows it counts |
| 4 | FreeRTOS port chosen by the CPUID revision; scheduler runs; heartbeat | the heartbeat log line every period |
| 5 | IWDG + supervisor | `watchdog 2000 ms, N tasks watched` at boot; a deliberate stall resets the board |
| 6 | Protocol link on USART6 (D0/D1) | `$PING N 00 *C3` → `$RSP S 04 pong*3F` |
| 7 | I2C1 sensor with the F7 `Timing` value | `GET temp` returns a real reading |
| 8 | SPI1 + ENC28J60 on the new pins | `ping`, then `curl /temp` (**phase 1 done**) |
| 9 | W25Q on SPI1 | the storage task mounts the file system |
| 10 | ETH MAC + LAN8742A netif, caches still **off** | `ping` and `curl` over the on-board RJ45 |
| 11 | caches **on**, MPU region for ETH buffers | the same tests pass; then measure the speed-up |
| 12 | RNG as an entropy source | ready for TLS work (separate plan) |

---

## 8. Things to confirm before wiring (the [to check] list)

1. B1 polarity on your board (measure it).
2. PA9/PA10 usage on the Nucleo-144 (USB OTG FS) in UM1974.
3. That PF12, PF13 and PF15 are free and routed to the Zio header on your board revision.
4. RM0410: flash wait states at 216 MHz, over-drive procedure, FPU type, cache sizes, USART register names, IWDG window register, bus matrix (DMA access to DTCM).
5. The F7 CMSIS header: TIM11 IRQ name; `DBGMCU_APB1_FZ_DBG_IWDG_STOP`; `HAL_GetUIDw0..2`.
6. FreeRTOS upstream `portable/GCC/ARM_CM7/ReadMe.txt` on r0p1 vs other revisions.
7. DWT LAR unlock needed or not (test).
8. ST's F767 linker template: RAM origin and length as one region.

---

## 9. Sources

- ST **UM1974**, STM32 Nucleo-144 boards (MB1137): <https://www.st.com/resource/en/user_manual/um1974-stm32-nucleo144-boards-mb1137-stmicroelectronics.pdf> (Ethernet section 7.11 checked in the session of 2026-12-26)
- Zephyr board files for `nucleo_f767zi`, read 2026-12-26: `boards/st/nucleo_f767zi/nucleo_f767zi.dts` (clocks, LEDs, button, USART3/USART6, I2C1, SPI1 with the PA7 warning, ETH pins, RNG) and `arduino_r3_connector.dtsi` (D0-D15 pin map), in <https://github.com/zephyrproject-rtos/zephyr>
- ST **RM0410**, STM32F76xxx/77xxx reference manual (not yet read for this plan)
- ST **AN4839**, L1 cache on STM32F7/H7 (not yet read for this plan)
- DWT unlock reports: stm32duino Arduino_Core_STM32 issue #371; Keil forum thread "Can't write into DWT Registers" (both seen as search results only)
