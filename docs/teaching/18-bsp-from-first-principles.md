# 18 — The BSP from First Principles (`bsp/`)

| | |
|---|---|
| Owner | Vamsi |
| Logged | 2026-12-26 |
| Scope | every file in `bsp/`, plus the lines of `app/main.c` and `app/FreeRTOSConfig.h` that the BSP depends on |
| Reader | someone who has written C but never brought up a microcontroller |
| Verified at | commit `c519987` on `feat/mbedtls-signed-ota`; line numbers below are from that commit |
| Status | ready to teach; nothing here was run on the board in this session (see the verification log at the end) |

Session guide for the evening: [17-session-guide-bsp-http-json-proto.md](17-session-guide-bsp-http-json-proto.md).

---

## 0. What "BSP" means in this repo

BSP stands for **Board Support Package**: the code that knows about *this chip on this board* and nothing else. Everything above it (tasks, HTTP, JSON, the registry) should not care which board it runs on.

In this repo the BSP answers five questions:

| Question | Answered by | File |
|---|---|---|
| Where does the program start, and where do code and data live? | the vector table, the linker script, the startup code | [startup_stm32f411retx.s](../../bsp/startup_stm32f411retx.s), [STM32F411RETX_FLASH.ld](../../bsp/STM32F411RETX_FLASH.ld), [system_stm32f4xx.c](../../bsp/system_stm32f4xx.c) |
| How fast does the chip run? | the clock tree | [clock.c](../../bsp/clock.c), [clock.h](../../bsp/clock.h), [stm32f4xx_hal_conf.h](../../bsp/stm32f4xx_hal_conf.h) |
| Who keeps time? | SysTick for FreeRTOS, TIM11 for the HAL | [hal_timebase_tim.c](../../bsp/hal_timebase_tim.c) |
| What happens when something goes wrong? | fault handlers, the hardware watchdog | [stm32f4xx_it.c](../../bsp/stm32f4xx_it.c), [iwdg.c](../../bsp/iwdg.c), [iwdg.h](../../bsp/iwdg.h) |
| What is on the board besides the chip? | the LED, the button, the Ethernet chip's control lines, the MAC address | [board.c](../../bsp/board.c), [board.h](../../bsp/board.h) |

Plus one file that keeps the C library quiet: [syscalls.c](../../bsp/syscalls.c).

The boundary rule for this repo: **`bsp/board.h` holds board facts that are not IO-layer peripherals** (LED, button, ENC28J60 interrupt and reset lines, the EXTI priority). **UART, SPI and I2C pins live in the IO board table** [app/io/io_board_f411.h](../../app/io/io_board_f411.h). The comment at [board.h:1-6](../../bsp/board.h#L1-L6) says exactly this.

The board: NUCLEO-F411RE. The chip: STM32F411RE, an Arm Cortex-M4 core with a single-precision floating-point unit (FPU), 512 KB of flash, 128 KB of RAM.

---

## 1. Two kinds of memory, one address space

### 1.1 Flash and RAM

| | Flash | SRAM ("RAM") |
|---|---|---|
| Keeps its contents without power | yes | no |
| What we put there | the program, constant tables, the starting values of variables | variables, stacks, heaps |
| Reading | fast (with wait states, see section 5) | fast |
| Writing | slow, needs an erase first, wears out | fast, unlimited |
| Size on the F411RE | 512 KB | 128 KB |
| Start address | `0x08000000` | `0x20000000` |

### 1.2 One address space

The Cortex-M core sees one flat 4 GB address space (32-bit addresses). Flash, RAM and every peripheral register sit at fixed addresses in it:

```
0x0000_0000  alias of flash (when booting from flash)
0x0800_0000  flash, 512 KB        -> program
0x2000_0000  SRAM, 128 KB          -> data, stacks
0x4000_0000  peripherals (GPIO, UART, SPI, timers, RCC, IWDG, ...)
0xE000_0000  core peripherals (NVIC, SysTick, SCB, DWT, CoreDebug)
```

"Writing a register" is just a store to one of these addresses. `IWDG->KR = 0xAAAA` in [iwdg.c:42](../../bsp/iwdg.c#L42) is a 32-bit store to the IWDG key register.

**Teach it this way:** "There is no special instruction for hardware. A peripheral is a set of addresses that do something when you read or write them."

---

## 2. Reset: the first two words decide everything

### 2.1 What the core does after power-on or reset

The Cortex-M core does two reads in hardware, before any of our code runs:

1. It reads the 32-bit word at address `0x00000000` and loads it into the **main stack pointer (MSP)**.
2. It reads the word at `0x00000004` and jumps there. That word is the address of `Reset_Handler`.

On the STM32, with the BOOT0 pin low (the NUCLEO default), address `0x00000000` is an alias of flash at `0x08000000`. So these two words are the first two words of our flash image.

The core starts in Thread mode, privileged, on the main stack. The startup file says so in its header comment ([startup_stm32f411retx.s:12-13](../../bsp/startup_stm32f411retx.s#L12-L13)).

### 2.2 The vector table

Those two words are the start of the **vector table**: a list of addresses, one per exception and interrupt. It is defined in assembly at [startup_stm32f411retx.s:127-143](../../bsp/startup_stm32f411retx.s#L127-L143):

```asm
g_pfnVectors:
  .word  _estack            /* 0x00: initial MSP            */
  .word  Reset_Handler      /* 0x04: first instruction      */
  .word  NMI_Handler        /* 0x08                          */
  .word  HardFault_Handler  /* 0x0C                          */
  ...
  .word  SVC_Handler        /* FreeRTOS starts the first task */
  .word  DebugMon_Handler
  .word  0
  .word  PendSV_Handler     /* FreeRTOS context switch       */
  .word  SysTick_Handler    /* FreeRTOS tick                 */
  /* External Interrupts */
  .word  WWDG_IRQHandler    /* IRQ 0, from line 146 on       */
  ...
```

16 system entries, then one entry per peripheral interrupt.

### 2.3 What it looks like in a real image

From an existing build in this repo (`build/demo-mqtt/eco-connect-gateway.elf`, built 2026-12-19; your addresses will differ), dumped with `llvm-objdump -s -j .isr_vector`:

```
 8000000 00000220 49620108 69510008 6b510008
```

The chip is little-endian, so read each group of four bytes backwards:

| Offset | Bytes | Word | Meaning |
|---|---|---|---|
| 0x00 | `00 00 02 20` | `0x20020000` | `_estack`: top of RAM = `0x20000000 + 128 KB` |
| 0x04 | `49 62 01 08` | `0x08016249` | `Reset_Handler` is at `0x08016248`; the low bit is set |
| 0x08 | `69 51 00 08` | `0x08005169` | `NMI_Handler` at `0x08005168`, low bit set |

**Why is the low bit set?** Cortex-M runs only the Thumb instruction set. Bit 0 of a jump address must be 1 to say "Thumb". The assembler and linker set it because `Reset_Handler` is marked as a function (`.type Reset_Handler, %function`, [line 60](../../bsp/startup_stm32f411retx.s#L60)). If bit 0 were 0, the core would fault on the very first instruction.

The `.isr_vector` section in that build is 408 bytes = 102 words = 16 system entries + 86 interrupt entries.

### 2.4 Weak handlers: why a missing handler does not break the build

Every handler name in the table is declared weak and aliased to `Default_Handler`, for example [startup_stm32f411retx.s:240-244](../../bsp/startup_stm32f411retx.s#L240-L244):

```asm
   .weak      NMI_Handler
   .thumb_set NMI_Handler,Default_Handler
```

"Weak" means: if any C file defines a function with the same name, the linker uses that one. If not, the entry points to `Default_Handler`, an endless loop ([lines 112-114](../../bsp/startup_stm32f411retx.s#L112-L114)).

So the names in [stm32f4xx_it.c](../../bsp/stm32f4xx_it.c) must match the table *exactly*. A typo (`EXTI4_IRQhandler`) compiles and links without a warning, and the first EXTI4 interrupt then spins forever in `Default_Handler`. **That is a classic bring-up bug; tell mentees about it.**

---

## 3. The linker script: where every byte goes

### 3.1 What the linker does

The compiler turns each `.c` file into an object file with named **sections**. The linker collects all sections from all object files and libraries, places them at addresses, and fills in every address that one file needs from another. The linker script tells it where memory is and what goes where.

### 3.2 The four sections every C programmer should know

```c
int counter = 5;          /* .data   : needs RAM (it changes) AND a starting value (5)        */
int total;                /* .bss    : needs RAM, starts at 0, no starting value to store     */
const int limit = 10;     /* .rodata : never changes, stays in flash                          */
void f(void) { }          /* .text   : code, stays in flash                                   */
```

`.data` is the interesting one. Its value 5 must survive power-off, so it is stored in flash. But the program writes to `counter`, so it must live in RAM while running. Someone has to copy it from flash to RAM at boot. That is the startup code's job (section 4).

### 3.3 Our script, block by block

[STM32F411RETX_FLASH.ld](../../bsp/STM32F411RETX_FLASH.ld):

| Lines | What | Why |
|---|---|---|
| [13](../../bsp/STM32F411RETX_FLASH.ld#L13) | `ENTRY(Reset_Handler)` | Tells the debugger and the ELF file where execution starts. The hardware does not read it; the hardware reads the vector table. |
| [15-19](../../bsp/STM32F411RETX_FLASH.ld#L15-L19) | `MEMORY { FLASH 512K at 0x08000000; RAM 128K at 0x20000000 }` | The two regions. The linker refuses to overfill either one. |
| [21](../../bsp/STM32F411RETX_FLASH.ld#L21) | `_estack = ORIGIN(RAM) + LENGTH(RAM)` | `0x20020000`. The stack grows downward from the top of RAM. |
| [25-26](../../bsp/STM32F411RETX_FLASH.ld#L25-L26) | `_Min_Heap_Size = 0x200`, `_Min_Stack_Size = 0x800` | 512 bytes of C-library heap and a 2 KB main stack, reserved (see the last row). |
| [31-36](../../bsp/STM32F411RETX_FLASH.ld#L31-L36) | `.isr_vector` first, with `KEEP` | First, so the vector table sits at `0x08000000`. `KEEP`, because the build uses `--gc-sections` ([Makefile:261](../../Makefile#L261)), which throws away sections nothing refers to. Nothing in C refers to the vector table by name; only the hardware uses it. Without `KEEP` the linker would delete it and the chip would not boot. |
| [38-89](../../bsp/STM32F411RETX_FLASH.ld#L38-L89) | `.text`, `.rodata`, exception tables, init arrays | All in flash. |
| [92-101](../../bsp/STM32F411RETX_FLASH.ld#L92-L101) | `.data ... > RAM AT> FLASH`, with `_sidata`, `_sdata`, `_edata` | Two addresses for the same bytes (next section). |
| [104-115](../../bsp/STM32F411RETX_FLASH.ld#L104-L115) | `.bss (NOLOAD) > RAM`, with `_sbss`, `_ebss` | `NOLOAD`: nothing to store in flash; the startup code writes zeros. |
| [118-126](../../bsp/STM32F411RETX_FLASH.ld#L118-L126) | `._user_heap_stack (NOLOAD)` | A **space check only**. It advances the location counter by heap + stack size. If that runs past the end of RAM, the link fails with "region RAM overflowed". It does not create a heap or a stack; the stack is at `_estack` regardless. It also defines `end` / `_end`, the first free byte after `.bss`, which `_sbrk` uses (section 8). |
| [128-133](../../bsp/STM32F411RETX_FLASH.ld#L128-L133) | `/DISCARD/ : { libc.a(*) libm.a(*) libgcc.a(*) }` | See 3.5. |

### 3.4 VMA and LMA: one variable, two addresses

`> RAM AT> FLASH` gives `.data` two addresses:

- **VMA** (virtual memory address): where the code *uses* it. In RAM, from `_sdata` to `_edata`.
- **LMA** (load memory address): where its starting values are *stored*. In flash, at `_sidata = LOADADDR(.data)` ([line 92](../../bsp/STM32F411RETX_FLASH.ld#L92)).

From the same 2026-12-19 build:

| Symbol | Value | Meaning |
|---|---|---|
| `_sdata` | `0x20000000` | first RAM byte of `.data` |
| `_edata` | `0x2000007C` | end of `.data`: only 124 bytes of initialised variables |
| `_sidata` | `0x0801C4D0` | where those 124 bytes are stored in flash |
| `_sbss` | `0x2000007C` | `.bss` starts right after `.data` |
| `_ebss` | `0x20016998` | about 90 KB of zero-initialised RAM (all task stacks, the FreeRTOS heap, lwIP pools, buffers) |
| `_estack` | `0x20020000` | top of RAM |

### 3.5 `/DISCARD/` and the "first match wins" rule

At first sight `/DISCARD/ : { libc.a(*) }` looks like it throws away the whole C library, `memcpy` included. It does not, because of one linker rule: **each input section goes to the first output section whose pattern matches it, in script order.**

`*(.text*)` in `.text` ([line 42](../../bsp/STM32F411RETX_FLASH.ld#L42)) comes earlier and already matched `memcpy`'s `.text.memcpy` section. `/DISCARD/` only collects the sections from those three libraries that no earlier rule matched (comments, notes and similar). It is a cleanup rule, and it is in ST's standard template.

### 3.6 The map file: proof of where things went

The build writes `build/.../eco-connect-gateway.map` (`-Wl,-Map=...,--cref`, [Makefile:261](../../Makefile#L261)). Open it and search for `ucHeap` (the FreeRTOS heap) or `req_buf` (the HTTP request buffer) to see their exact RAM addresses and sizes. **Homework item for mentees: find the five biggest RAM users in the map.**

---

## 4. Startup code: making C possible

### 4.1 Why C needs help before `main()`

C promises two things before `main()` runs: initialised globals hold their values (`counter == 5`), and other globals are zero (`total == 0`). RAM holds random bits at power-on. Nobody has set it up yet. `Reset_Handler` does it, in assembly, because C is not usable until it is done.

### 4.2 `Reset_Handler`, line by line

[startup_stm32f411retx.s:61-101](../../bsp/startup_stm32f411retx.s#L61-L101):

| Lines | What it does | In C terms |
|---|---|---|
| [62](../../bsp/startup_stm32f411retx.s#L62) | `ldr sp, =_estack` | The hardware already did this from word 0. Doing it again makes the code also work when a debugger or bootloader jumps straight to `Reset_Handler`. |
| [64-79](../../bsp/startup_stm32f411retx.s#L64-L79) | copy `_sidata` → `_sdata` until `_edata`, 4 bytes at a time | `memcpy(&_sdata, &_sidata, &_edata - &_sdata);` |
| [81-93](../../bsp/startup_stm32f411retx.s#L81-L93) | store 0 from `_sbss` to `_ebss` | `memset(&_sbss, 0, &_ebss - &_sbss);` |
| [96](../../bsp/startup_stm32f411retx.s#L96) | `bl SystemInit` | FPU on (next section) |
| [98](../../bsp/startup_stm32f411retx.s#L98) | `bl __libc_init_array` | runs the functions listed in `.preinit_array` / `.init_array` (C++ constructors, `__attribute__((constructor))`). In this C project the list is short or empty. |
| [100](../../bsp/startup_stm32f411retx.s#L100) | `bl main` | our code |

Why 4 bytes at a time is safe: the linker script aligns the section starts and ends to 4 (`. = ALIGN(4);` at lines 95, 99, 106, 112).

### 4.3 `SystemInit`: switch the FPU on

[system_stm32f4xx.c:168-173](../../bsp/system_stm32f4xx.c#L168-L173):

```c
#if (__FPU_PRESENT == 1) && (__FPU_USED == 1)
  SCB->CPACR |= ((3UL << 10*2)|(3UL << 11*2));  /* set CP10 and CP11 Full Access */
#endif
```

The FPU is **off** after reset. The first floating-point instruction would raise a UsageFault (the "no coprocessor" fault). The build uses the FPU everywhere: `-mfpu=fpv4-sp-d16 -mfloat-abi=hard` ([Makefile:35](../../Makefile#L35)), and the compiler may emit FPU instructions in code that does not look like float code (for example `snprintf` inside the C library). So this line must run before anything else, and it does, before `main`.

FreeRTOS uses the matching port, `portable/GCC/ARM_CM4F` ([Makefile:129](../../Makefile#L129)), which saves the FPU registers on a context switch when a task has used them.

**A confusing line you will see:** [startup_stm32f411retx.s:30](../../bsp/startup_stm32f411retx.s#L30) says `.fpu softvfp`. It is an assembler directive for that one file, which contains no floating-point code. It does not change how the C code is built. It is harmless.

### 4.4 The `HSE_VALUE` trap (worth a slide)

`system_stm32f4xx.c` defines a default crystal frequency of **25 MHz** ([line 51-53](../../bsp/system_stm32f4xx.c#L51-L53)) if nobody defined `HSE_VALUE` earlier. Our board's external clock is **8 MHz**. If the 25 MHz default won, the HAL would calculate every clock wrong: UART baud rates and the tick would be off by a factor of 25/8.

It does not win, and the reason is an include chain, verified in this repo:

1. [system_stm32f4xx.c:49](../../bsp/system_stm32f4xx.c#L49) includes `stm32f4xx.h`.
2. `stm32f4xx.h` line 287 (in `third_party/cmsis/Device/ST/STM32F4xx/Include/`) includes `stm32f4xx_hal.h` when `USE_HAL_DRIVER` is defined. The Makefile defines it ([Makefile:37](../../Makefile#L37)).
3. `stm32f4xx_hal.h` includes our [stm32f4xx_hal_conf.h](../../bsp/stm32f4xx_hal_conf.h), which sets `HSE_VALUE` to 8 MHz ([lines 98-100](../../bsp/stm32f4xx_hal_conf.h#L98-L100)).
4. By the time line 51 asks `#if !defined (HSE_VALUE)`, it is already 8 MHz.

**Lesson for mentees:** a default buried in a vendor file plus one missing `-D` flag, and every timing on the board is wrong. Check it in every new project.

---

## 5. Clocks: how fast, and from where

### 5.1 What a clock is

Every flip-flop in the chip changes state on a clock edge. The CPU, the bus, each peripheral: each runs from a clock signal. Faster clock = more work per second, more current.

### 5.2 Clock sources on this board

| Source | Frequency | Accuracy | Where |
|---|---|---|---|
| HSI (internal RC oscillator) | 16 MHz | about 1 % (RC, varies with temperature) | inside the chip; the chip runs on it after reset |
| HSE in **bypass** mode | 8 MHz | crystal accuracy | the ST-LINK part of the NUCLEO board outputs a clock (its MCO pin) into the STM32's OSC_IN. "Bypass" means: no crystal on our pins, take this signal as is. |
| LSI (internal low-speed RC) | about 32 kHz | poor (section 7) | drives the watchdog |

### 5.3 The PLL: making 100 MHz out of 8 MHz

A PLL (phase-locked loop) multiplies a clock. The F411 PLL has three dividers/multipliers that matter here: M, N, P. The comment at [clock.c:1-12](../../bsp/clock.c#L1-L12) has the arithmetic:

```
HSE 8 MHz  / M 4   = 2 MHz      (VCO input; 2 MHz is the value ST recommends against jitter)
2 MHz      x N 100 = 200 MHz    (VCO output)
200 MHz    / P 2   = 100 MHz    SYSCLK (the F411's maximum)
200 MHz    / Q 4   = 50 MHz     (would feed USB; USB is not used)
```

Then the bus dividers ([clock.c:51-56](../../bsp/clock.c#L51-L56)):

| Clock | Divider | Frequency | Limit | Who uses it here |
|---|---|---|---|---|
| HCLK (core, AHB) | /1 | 100 MHz | 100 | CPU, DMA, GPIO |
| PCLK1 (APB1) | /2 | 50 MHz | 50 | USART2 (console), SPI2 (ENC28J60 + W25Q), I2C1 (sensor) |
| PCLK2 (APB2) | /1 | 100 MHz | 100 | USART1 (serial link), TIM11 (HAL tick) |

Two numbers mentees can now derive themselves:
- SPI2 runs at 50 MHz / 4 = **12.5 MHz** ([io_board_f411.h:38](../../app/io/io_board_f411.h#L38)). The ENC28J60 allows up to 20 MHz.
- The timers on APB1 run at **2 × PCLK1 = 100 MHz**, because the APB1 prescaler is not 1. This rule shows up again in section 6.

### 5.4 Flash wait states

Flash cannot deliver an instruction every cycle at 100 MHz. The CPU must wait. `FLASH_LATENCY_3` ([clock.c:57](../../bsp/clock.c#L57)) = 3 wait states, the value RM0383 (table 6) gives for 2.7-3.6 V at 90-100 MHz. The voltage regulator must be in scale 1 for 100 MHz ([clock.c:42](../../bsp/clock.c#L42)).

**Order matters:** raise the wait states *before* raising the clock, lower them *after* lowering it. `HAL_RCC_ClockConfig` does this in the right order for us. Get it wrong in bare metal and the CPU reads garbage instructions.

### 5.5 The fallback

[clock.c:44-49](../../bsp/clock.c#L44-L49):

```c
if (pll_start(RCC_PLLSOURCE_HSE, 4U) != HAL_OK) {      /* 8 MHz / 4 = 2 MHz */
    src = CLOCK_SRC_HSI_FALLBACK;
    if (pll_start(RCC_PLLSOURCE_HSI, 8U) != HAL_OK) {  /* 16 MHz / 8 = 2 MHz */
        return CLOCK_SRC_FAILED;
    }
}
```

If the HSE does not start (a solder bridge changed, a board without the ST-LINK clock), the same PLL is fed from the HSI with M = 8. The VCO input is 2 MHz again, so N and P stay the same and the rest of the firmware sees the same 100 MHz. `main()` prints which source won: `SYSCLK=100000000 src=HSE` ([main.c:50](../../app/main.c#L50)). If you ever see `src=HSI`, the clock is still right but less accurate: baud rates drift with temperature.

`clock_source_t` ([clock.h:6-10](../../bsp/clock.h#L6-L10)) is the return type: HSE, HSI, or FAIL. **Design point for mentees:** the function reports what happened instead of hiding it.

---

## 6. Who owns time

### 6.1 Two clients, one SysTick

SysTick is a 24-bit down-counter inside every Cortex-M core, made for one job: a periodic interrupt. Two pieces of software want a 1 ms tick:

- **FreeRTOS** counts ticks for `vTaskDelay`, timeouts and time slicing. `configTICK_RATE_HZ 1000` ([FreeRTOSConfig.h:16](../../app/FreeRTOSConfig.h#L16)).
- **The ST HAL** counts milliseconds for `HAL_GetTick()`, which every HAL timeout (`HAL_UART_Transmit(..., timeout)`) uses, and for `HAL_Delay()`.

FreeRTOS gets SysTick. [FreeRTOSConfig.h:92-94](../../app/FreeRTOSConfig.h#L92-L94) renames the kernel's handlers to the vector table names:

```c
#define vPortSVCHandler     SVC_Handler
#define xPortPendSVHandler  PendSV_Handler
#define xPortSysTickHandler SysTick_Handler
```

So the `SysTick_Handler` entry in the vector table is the FreeRTOS tick handler.

### 6.2 The HAL gets TIM11

The HAL's own `HAL_InitTick()` is declared `__weak` (`stm32f4xx_hal.c` line 253 in `third_party/`). [hal_timebase_tim.c](../../bsp/hal_timebase_tim.c) defines a strong one that uses timer TIM11 instead:

| Lines | What |
|---|---|
| [15-20](../../bsp/hal_timebase_tim.c#L15-L20) | timer clock = PCLK2, or 2 × PCLK2 if the APB2 prescaler is not 1 (the rule from 5.3) |
| [31](../../bsp/hal_timebase_tim.c#L31) | prescaler = timer clock / 1 MHz − 1 → the counter counts microseconds |
| [32](../../bsp/hal_timebase_tim.c#L32) | period = 1000 − 1 → one update interrupt per millisecond |
| [40-41](../../bsp/hal_timebase_tim.c#L40-L41) | NVIC priority = `TickPriority` (15, from `TICK_INT_PRIORITY`, [hal_conf:151](../../bsp/stm32f4xx_hal_conf.h#L151)) |
| [57-63](../../bsp/hal_timebase_tim.c#L57-L63) | the interrupt handler: clear the flag, `HAL_IncTick()` |

**Why the prescaler is recomputed:** `HAL_Init()` calls `HAL_InitTick()` at reset, when the chip runs at 16 MHz on the HSI. After `clock_init()` switches to 100 MHz, the same prescaler would make the tick 6.25 times too fast. `HAL_RCC_ClockConfig()` calls `HAL_InitTick()` again after the switch (`stm32f4xx_hal_rcc.c` line 722), and the code reads the live bus clock each time (comment at [hal_timebase_tim.c:6-7](../../bsp/hal_timebase_tim.c#L6-L7)).

### 6.3 The BASEPRI window (the deepest idea of the evening)

**BASEPRI** is a Cortex-M register. Write a priority value N to it, and every interrupt whose priority value is N or higher (that is, equally or less urgent) is held back. Interrupts with a lower number still run. FreeRTOS uses it for critical sections instead of switching all interrupts off.

The surprise: **calling any FreeRTOS API before `vTaskStartScheduler()` leaves BASEPRI raised until the scheduler starts.** The mechanism is in the port, verified in `third_party/freertos/portable/GCC/ARM_CM4F/port.c`:

- `uxCriticalNesting` starts at `0xaaaaaaaa` (line 161), not 0.
- `vPortEnterCritical()` raises BASEPRI and increments the count (lines 476-479).
- `vPortExitCritical()` decrements it and lowers BASEPRI **only when the count reaches 0** (lines 494-502).
- Before the scheduler starts, the count never reaches 0. `xPortStartScheduler()` sets it to 0 (line 443), and only then do interrupts at 5..15 run.

This is deliberate: an interrupt must not try to switch to a task before tasks exist.

In this repo the first FreeRTOS call is `log_init()`, which creates a queue ([main.c:42](../../app/main.c#L42)). From there to [main.c:68](../../app/main.c#L68), interrupts at priority 5..15 are held back. That includes **TIM11 at 15, so the HAL tick stops**:

- `HAL_Delay(10)` in that window loops forever: `uwTick` never changes.
- Any HAL call with a timeout, for example `HAL_SPI_Transmit(..., 100)`, never times out.

The rule is written at the top of [main.c:5-9](../../app/main.c#L5-L9). The tool for delays in that window is `board_delay_busy_ms()` ([board.c:61-74](../../bsp/board.c#L61-L74)). It counts CPU cycles on the DWT cycle counter `DWT->CYCCNT`, a core register that needs no interrupt. Both chip drivers use it for exactly this reason: [enc28j60.c:71](../../drivers/enc28j60/enc28j60.c#L71) and [w25q.c:70](../../drivers/w25q/w25q.c#L70), each with the comment "HAL tick may be masked before the scheduler". The console is also written in polled mode until the scheduler runs (comment at [main.c:41](../../app/main.c#L41)).

**How to teach it:** draw the `main()` timeline on the board, mark "first FreeRTOS call" and "scheduler start", and shade the window between them. Then ask: "What happens if I put `HAL_Delay(100)` here?"

---

## 7. Interrupt priorities

### 7.1 Numbers: lower is more urgent

The NVIC (nested vectored interrupt controller) gives each interrupt a priority. The STM32F4 implements 4 priority bits ([FreeRTOSConfig.h:67](../../app/FreeRTOSConfig.h#L67)): 16 levels, **0 most urgent, 15 least**. `HAL_Init()` selects priority group 4 (`stm32f4xx_hal.c` line 173): all 4 bits decide preemption, none are used for sub-priority.

### 7.2 The line at 5

[FreeRTOSConfig.h:68-72](../../app/FreeRTOSConfig.h#L68-L72):

```c
#define configLIBRARY_LOWEST_INTERRUPT_PRIORITY      15
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY  5
#define configKERNEL_INTERRUPT_PRIORITY      (15 << (8 - 4))   /* 0xF0 */
#define configMAX_SYSCALL_INTERRUPT_PRIORITY ( 5 << (8 - 4))   /* 0x50 */
```

- An interrupt that calls a FreeRTOS `...FromISR()` function must have priority **5 or higher in number** (5..15). FreeRTOS's critical sections mask exactly those, so the kernel's data is safe.
- Priorities 0..4 are never masked by FreeRTOS, so they have the lowest latency, but they **must not call any FreeRTOS function**.
- The kernel itself (PendSV, SysTick) runs at 15, the least urgent.
- The shift by `8 - 4` is there because the NVIC stores priorities in the top bits of an 8-bit field. Priority 5 is written as `0x50`.

### 7.3 Priorities used in this repo

| Interrupt | Priority | Set in | Calls FreeRTOS? |
|---|---|---|---|
| USART1 (serial link, protocol) | 5 | [io_board_f411.h:24](../../app/io/io_board_f411.h#L24) | yes |
| EXTI4 (ENC28J60 INT) | 6 | [board.h:29](../../bsp/board.h#L29) | yes |
| USART2 (console) | 7 | [io_board_f411.h:27](../../app/io/io_board_f411.h#L27) | yes |
| TIM11 (HAL tick) | 15 | [hal_conf:151](../../bsp/stm32f4xx_hal_conf.h#L151) | no |
| PendSV, SysTick (kernel) | 15 | the port | they are the kernel |

All of them are at 5 or higher. Nothing in this repo uses 0..4. The IO layer writes the bounds down: `IO_IRQ_PRIO_MIN 5U` "= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY" ([io.h:94-95](../../app/io/io.h#L94-L95)). A priority changed at run time with `IO_IOCTL_SET_INTERRUPT_PRIORITY` is range-checked in the IO core first ([io_core.c:135-139](../../app/io/io_core.c#L135-L139), `check_range(v, IO_IRQ_PRIO_MIN, IO_IRQ_PRIO_MAX)`), and only then reaches the NVIC in the driver ([io_uart.c:239-241](../../app/io/io_uart.c#L239-L241)). So a caller cannot move a UART below the line at 5.

### 7.4 Interrupt handlers stay tiny

[stm32f4xx_it.c:50-56](../../bsp/stm32f4xx_it.c#L50-L56): the ENC28J60 interrupt clears the EXTI flag and calls `enc28j60_int_isr()`. That function ([enc28j60.c:463-473](../../drivers/enc28j60/enc28j60.c#L463-L473)) only does `vTaskNotifyGiveFromISR()` to wake the network task, then `portYIELD_FROM_ISR()`. All SPI traffic with the chip happens in the task.

**Why:** an SPI exchange takes many microseconds and needs the bus mutex (the SPI bus is shared with the W25Q flash). A mutex cannot be taken in an interrupt. The handler only says "something happened"; the task does the work.

### 7.5 Fault handlers

`HardFault_Handler` and its friends ([stm32f4xx_it.c:14-43](../../bsp/stm32f4xx_it.c#L14-L43)) are endless loops, "so a debugger shows the stacked PC/LR" ([line 20](../../bsp/stm32f4xx_it.c#L20)). Without a debugger attached, the watchdog (next section) is no longer fed, so the board resets about 2 s later. A fault therefore becomes a reboot, and the next boot logs `last reset by the watchdog` ([main.c:47-49](../../app/main.c#L47-L49)).

---

## 8. Watchdog, syscalls, board

### 8.1 The independent watchdog (IWDG)

**What it is:** a down-counter that resets the chip when it reaches 0. Software must reload it ("feed" it) regularly. If the software hangs, feeding stops and the chip resets. "Independent" because it runs from its own clock, the LSI, so it keeps working even if the main clock fails.

**The formula** ([iwdg.c:4](../../bsp/iwdg.c#L4)): `t = (RLR + 1) × prescaler / f_LSI`. With prescaler 64 and a nominal 32 kHz LSI, one count is 2 ms. The reload register has 12 bits, so the maximum is 4096 × 2 ms ≈ 8.2 s ([iwdg.c:22-24](../../bsp/iwdg.c#L22-L24) caps it at `0x0FFF`; [iwdg.h:11](../../bsp/iwdg.h#L11) says "up to 8000").

**The key sequence** ([iwdg.c:31-37](../../bsp/iwdg.c#L31-L37)):

| Write to `IWDG->KR` | Meaning |
|---|---|
| `0xCCCC` | start (also starts the LSI). From now on it **cannot be stopped**; only a reset clears it. |
| `0x5555` | unlock `PR` and `RLR` for writing |
| then write `PR = 4` (/64) and `RLR = reload − 1`, wait until `SR` is 0 (the update reached the low-speed clock domain) | |
| `0xAAAA` | reload ("feed") |

Magic keys exist so a stray pointer write cannot stop or change the watchdog by accident.

**The LSI is inaccurate.** 17 to 47 kHz across parts and temperature ([iwdg.c:5-6](../../bsp/iwdg.c#L5-L6)). The supervisor starts it with 2000 ms ([supervisor.h:26](../../app/core/supervisor.h#L26)): reload = 2000 × 500 / 1000 = 1000 counts. The real timeout is 1000 × 64 / f_LSI = **1.36 s at 47 kHz to 3.76 s at 17 kHz**. Rule: feed well inside the shortest case. The supervisor feeds every 250 ms ([supervisor.h:25](../../app/core/supervisor.h#L25)).

**Two practical lines:**
- [iwdg.c:29](../../bsp/iwdg.c#L29): `DBGMCU->APB1FZ |= DBG_IWDG_STOP` freezes the watchdog while the debugger halts the core. Without it, every breakpoint would reset the board after 2 s.
- [iwdg.c:45-50](../../bsp/iwdg.c#L45-L50): `iwdg_caused_reset()` reads the `IWDGRSTF` flag in `RCC->CSR`, then writes `RMVF` to clear all reset flags (otherwise they stay set across resets). `main()` calls it early ([main.c:40](../../app/main.c#L40)) and logs a warning if the last reset came from the watchdog.

**Who feeds it:** the supervisor task only, and only while every watched task has checked in on time ([supervisor.c:154-159](../../app/core/supervisor.c#L154-L159)). That link between "a task is late" and "the board resets" is the subject of note 21.

### 8.2 Syscalls: keeping the C library happy

The C library (newlib-nano, `--specs=nano.specs`, [Makefile:260](../../Makefile#L260)) expects an operating system underneath: `_write` for `printf`, `_sbrk` for `malloc`, `_close`, `_fstat` and others. If any part of the program pulls in stdio or `exit()`, these symbols must exist or the link fails. [syscalls.c](../../bsp/syscalls.c) provides minimal versions:

| Function | Lines | Behaviour |
|---|---|---|
| `_close`, `_read`, `_kill`, ... | [25-31](../../bsp/syscalls.c#L25-L31) | report failure (`errno` set) |
| `_write` | [34-39](../../bsp/syscalls.c#L34-L39) | `__attribute__((weak))`, returns `len` and discards the data. **Nothing in this repo overrides it**, so `printf` output goes nowhere. Logging goes through `log_write()` → the log task → `/UART2/` instead. |
| `_sbrk` | [48-66](../../bsp/syscalls.c#L48-L66) | hands out RAM from `_end` (after `.bss`) up to `_estack − _Min_Stack_Size`. Past that it returns −1 with `ENOMEM` instead of letting the heap grow into the main stack. |

Two heaps, not to be confused:
- the **newlib heap** (`malloc`, via `_sbrk`): intended to be unused; the comment says nothing should call `malloc()` ([syscalls.c:6-7](../../bsp/syscalls.c#L6-L7));
- the **FreeRTOS heap** (`heap_4`, 16 KB, [FreeRTOSConfig.h:50](../../app/FreeRTOSConfig.h#L50)): a static array `ucHeap` in `.bss`, used for lwIP's OS objects (mailboxes, semaphores).

### 8.3 `board.c`: the parts of the board that are not the chip

| Lines | What | The detail worth teaching |
|---|---|---|
| [10-12](../../bsp/board.c#L10-L12) | enable GPIOA/B/C clocks | Every peripheral is unclocked after reset. Writing to an unclocked peripheral does nothing. This is the number one bring-up mistake. |
| [16-21](../../bsp/board.c#L16-L21) | LD2 (PA5) as output | The pin level is written **before** `HAL_GPIO_Init`. Then the pin goes straight to the right level when it turns into an output, with no glitch. |
| [23-26](../../bsp/board.c#L23-L26) | B1 (PC13) as input, no pull | The NUCLEO-F411RE has an external pull-up; the button is active low ([board.h:18](../../bsp/board.h#L18), read at [board.c:88](../../bsp/board.c#L88)). |
| [28-34](../../bsp/board.c#L28-L34) | ENC28J60 reset line (PC5) driven high | Same "level first, then output" order. RST is active low, so high = chip running. |
| [37-47](../../bsp/board.c#L37-L47) | MAC address `02:EC:xx:xx:xx:xx` | `0x02` in the first byte = "locally administered, unicast" (we bought no IEEE address block). The low 4 bytes are the XOR of the three 32-bit words of the chip's 96-bit unique ID. Two boards *can* collide (folding 96 bits into 32), but it is unlikely on a small LAN. |
| [49-59](../../bsp/board.c#L49-L59) | PC4 as EXTI4, falling edge, pull-up, NVIC priority 6 | the ENC28J60 INT line is active low |
| [61-74](../../bsp/board.c#L61-L74) | `board_delay_busy_ms` | enables the DWT cycle counter if needed, then waits `SystemCoreClock / 1000` cycles per millisecond. The unsigned subtraction `CYCCNT - t0` stays correct when the counter wraps (every 43 s at 100 MHz). |

---

## 9. Putting it together: the boot order in `main()`

[main.c:35-74](../../app/main.c#L35-L74), with the reason for each position:

| # | Line | Call | Why here |
|---|---|---|---|
| 1 | 37 | `HAL_Init()` | priority group 4, first `HAL_InitTick()` (TIM11 at 16 MHz) |
| 2 | 38 | `clock_init()` | 100 MHz; TIM11 is re-set for the new clock |
| 3 | 39 | `board_init()` | GPIO clocks, LED, button, ENC reset line |
| 4 | 40 | `iwdg_caused_reset()` | read the reset cause before anything can clear it |
| 5 | 41 | `io_open("/UART2/")` | console, polled until the scheduler runs |
| 6 | 42 | `log_init()` | **first FreeRTOS call: the BASEPRI window opens** |
| 7 | 44-51 | banner, `SYSCLK=...`, FreeRTOS version | proves clock and console work |
| 8 | 53 | `sup_start()` | first, so every later task can register with it |
| 9 | 54 | `commands_init()` | the registry table, before anything that serves it |
| 10 | 55-63 | SPI2, network, sensor, app, storage, proto, HTTP | create tasks; nothing runs yet |
| 11 | 64-67 | heartbeat, optional demo | |
| 12 | 68 | `vTaskStartScheduler()` | **the window closes**; tasks start; the supervisor starts the IWDG ([supervisor.c:104-106](../../app/core/supervisor.c#L104-L106)) |
| 13 | 71-73 | `io_panic_puts("scheduler failed")` | only if the idle or timer task could not be created |

---

## 10. Glossary

| Term | Plain meaning |
|---|---|
| BSP | code that knows this board; everything above it should not |
| Vector table | list of addresses: initial stack pointer, then one handler per exception or interrupt |
| MSP | main stack pointer; used before the scheduler and by every interrupt afterwards |
| Thumb bit | bit 0 of a jump address; must be 1 on Cortex-M |
| Weak symbol | a default definition that any normal definition with the same name replaces |
| Section | a named block of code or data in an object file (`.text`, `.data`, `.bss`, `.rodata`) |
| VMA / LMA | where data is used (RAM) / where its starting value is stored (flash) |
| `KEEP` | linker: never garbage-collect this section |
| PLL | circuit that multiplies a clock frequency |
| HSE bypass | external clock signal taken as is, no crystal on our pins |
| Wait state | extra CPU cycle spent waiting for flash |
| SysTick | core timer; owned by FreeRTOS here |
| BASEPRI | register that holds back interrupts of a given priority and less urgent |
| NVIC | the interrupt controller; 16 priority levels on this chip |
| IWDG | independent watchdog on the LSI clock; cannot be stopped once started |
| LSI | low-speed internal RC oscillator, about 32 kHz, inaccurate |
| DWT CYCCNT | core register that counts CPU cycles |
| newlib-nano | the small C library used by the build |

---

## 11. Questions to ask mentees (with answers)

1. **The chip resets. What are the first two things the core does, and where do the values come from?**
   It loads MSP from address 0 and PC from address 4. Those are the first two words of the vector table, which the linker placed at the start of flash, which is aliased at address 0.
2. **`int x = 7;` at file scope. Where is the 7 when power is off? Where is `x` while running? Who moves it?**
   In flash, at `_sidata` plus an offset. In RAM between `_sdata` and `_edata`. `Reset_Handler`'s copy loop.
3. **What happens if you remove `KEEP` from `.isr_vector`?**
   `--gc-sections` may remove the vector table, because no code refers to it. The board does not boot.
4. **Suppose `HSE_VALUE` had stayed at the 25 MHz default. The PLL is hardware, so the chip still runs at 100 MHz. Why would the console print garbage?**
   The HAL never measures the clock; it calculates it from `HSE_VALUE`. It would compute SYSCLK = 25 / 4 × 100 / 2 = 312.5 MHz (and `main()` would print `SYSCLK=312500000`), set the UART baud divisors for that, and the real baud rate would be 8/25 of 115200. On the HSI fallback the console would be fine, because that path uses `HSI_VALUE`. A wrong constant shows up only on the path that uses it.
5. **Why does `HAL_Delay(10)` hang between `log_init()` and `vTaskStartScheduler()`, while `board_delay_busy_ms(10)` works?**
   FreeRTOS keeps BASEPRI raised, so the TIM11 interrupt (priority 15) is held back and `uwTick` never advances. The DWT cycle counter counts without any interrupt.
6. **An engineer sets the USART1 priority to 3 "for speed". What breaks?**
   USART1's handler calls FreeRTOS `FromISR` functions. At 3 it is not masked by FreeRTOS critical sections, so it can corrupt kernel data. With `configASSERT` defined, the port's priority check catches it; without it, you get random crashes much later.
7. **The watchdog is started with 2000 ms. What is the shortest real timeout, and why does it matter?**
   About 1.36 s (LSI at 47 kHz). Feeding every 1.5 s would work on one board and reset another.
8. **Why does `board_init()` write the LED pin before configuring it as an output?**
   So the pin never shows a wrong level for the moment between "output enabled" and "level written".

---

## 12. Homework and reading

**Do (on the bench):**
1. Build (`make`) and open the `.map` file. Find `g_pfnVectors`, `_sidata`, `ucHeap`, `req_buf`. List the five largest RAM users.
2. Run `arm-none-eabi-objdump -s -j .isr_vector build/eco-connect-gateway.elf | head -3` and decode words 0 and 1 by hand, as in section 2.3.
3. Flash the board, read the boot log, and confirm `SYSCLK=100000000 src=HSE`.
4. Put `HAL_Delay(10)` right after `log_init()` in a scratch branch, flash it, and watch it hang. Replace it with `board_delay_busy_ms(10)`. (Do not commit this.)
5. Remove the `DBGMCU` freeze line in a scratch branch, set a breakpoint, wait 3 s, continue, and watch the board reset.

**Read:**
- Arm *Cortex-M4 Devices Generic User Guide*: the exception model, the vector table, BASEPRI, CPACR.
- ST **RM0383** (STM32F411 reference manual): RCC (PLL, bus prescalers), flash latency (table 6), IWDG, the reset flags in `RCC_CSR`.
- GNU `ld` manual: `MEMORY`, `SECTIONS`, `AT>`, `KEEP`, `LOADADDR`, `/DISCARD/`.
- FreeRTOS.org, *Running the RTOS on an ARM Cortex-M Core*: the interrupt-priority page that explains `configMAX_SYSCALL_INTERRUPT_PRIORITY`.
- In this repo: [12-supervisor-task.md](12-supervisor-task.md) (who feeds the watchdog), [06-end-to-end-code-flow.md](06-end-to-end-code-flow.md) (boot to running system).

---

## 13. Verification log

| Claim | How it was checked |
|---|---|
| All `bsp/` line numbers | read from the files at commit `c519987` |
| Vector table words, symbol addresses, section sizes | `llvm-objdump -s -j .isr_vector` and `llvm-nm` on `build/demo-mqtt/eco-connect-gateway.elf` (a build from 2026-12-19; layout is the same today, addresses differ per build) |
| `HSE_VALUE` include chain | `system_stm32f4xx.c:49`, `stm32f4xx.h:287`, `stm32f4xx_hal_conf.h:98-100`, `Makefile:37` (`-DUSE_HAL_DRIVER`) |
| BASEPRI stays raised before the scheduler | FreeRTOS `port.c` (ARM_CM4F, vendored): lines 161, 443, 476-479, 494-502 |
| HAL weak tick, priority group, tick re-init | `stm32f4xx_hal.c` lines 173, 176, 253; `stm32f4xx_hal_rcc.c` line 722 |
| Nothing overrides `_write` | `grep` for `_write` definitions in `app/`, `drivers/`, `middleware/` |
| Both drivers use the busy delay before the scheduler | `enc28j60.c:71`, `w25q.c:70` |
| IWDG timeout range 1.36-3.76 s | arithmetic from `iwdg.c` (reload 1000, prescaler 64) and the LSI range quoted in its comment (17-47 kHz) |
| Not done | nothing in this note was run on the board in this session |
