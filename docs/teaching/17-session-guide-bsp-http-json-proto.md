# 17 — Session Guide: BSP, HTTP + JSON, and the Serial Demo (2 hours)

| | |
|---|---|
| Owner | Vamsi |
| Logged | 2026-12-26 |
| Use | read tonight, teach the next session from it |
| Notes behind it | [18 BSP](18-bsp-from-first-principles.md), [19 HTTP + JSON + registry](19-http-json-and-the-registry.md), [20 serial protocol](20-serial-protocol-the-second-door.md), [21 the slow-client bug](21-bug-slow-http-client-resets-the-board.md), [22 F767 port plan](22-porting-to-nucleo-f767zi.md), [23 SQLite decision](23-sqlite-should-we.md), [24 the fix in plain words + reading order](24-the-fix-in-plain-words-and-reading-order.md) |
| Verified at | commit `c519987`; host tests 1053 checks, all pass (2026-12-26) |

---

## 1. Your preparation (about 3.5 hours, in this order)

| # | Read | Time | Goal |
|---|---|---|---|
| 1 | Note 18, sections 0-4 with the files open | 45 min | explain reset → `main()` without notes |
| 2 | Note 18, sections 5-9 | 45 min | draw the clock tree and the BASEPRI timeline from memory |
| 3 | Note 19 | 40 min | trace `GET /temp` through the 15 hops |
| 4 | Note 20 | 15 min | compute one checksum by hand |
| 5 | Note 21, sections 1-8 | 30 min | tell the shop story in two minutes |
| 6 | Notes 22, 23 | 15 min | answer "F767?" and "SQLite?" in one sentence each |
| 7 | Note 24, Part 2 (on branch `fix/http-deadline-netconn-write`) | 30 min | explain each change of the fix in one sentence |

"Note NN" is the file `docs/teaching/NN-<name>.md`. Note 24, Part 1, lists every note in order with the exact code files to open next to it.

Self-check before the session. If you can answer these without looking, you are ready:
1. What are the first two words of flash, and who reads them?
2. Why does `HAL_Delay()` hang between `log_init()` and `vTaskStartScheduler()`?
3. Why does a getter write members and not a whole object?
4. What is the checksum of `GET S 04 temp`, and how is it computed?
5. Why can a slow client reset the board?

---

## 2. Equipment

- NUCLEO-F411RE with the ENC28J60 module wired, flashed with a fresh `make` build
- USB cable (ST-LINK: power, flashing, console on USART2)
- USB-UART adapter, **3.3 V logic**, wired to PA9/PA10/GND (note 20, section 4.1)
- Ethernet cable to the same switch as the PC; the PC on 192.168.1.x (board default 192.168.1.50)
- On the PC: two serial terminals at 115200, `curl`, `python3`, the repo checked out (`make test` works)

---

## 3. The run sheet

| Time | Block | Say (the one sentence) | Show | Ask |
|---|---|---|---|---|
| 0-5 | The map | "Today: from power-on to two doors into one registry." | one picture: reset → startup → `main()` → tasks → HTTP and serial → registry | "What runs before `main()`?" |
| 5-20 | A, B: reset, vector table, linker | "The chip reads two words, then everything depends on where the linker put things." | [startup:127-143](../../bsp/startup_stm32f411retx.s#L127-L143), the decoded words in note 18 §2.3, [linker script](../../bsp/STM32F411RETX_FLASH.ld) §3.3 table | "Where is the 5 of `int counter = 5;` when power is off?" |
| 20-30 | C: startup | "C needs RAM set up before it can run." | [Reset_Handler:61-101](../../bsp/startup_stm32f411retx.s#L61-L101), FPU line in `SystemInit`, the `HSE_VALUE` trap | "What breaks if `HSE_VALUE` stays at 25 MHz?" |
| 30-40 | D: clocks | "8 MHz in, 100 MHz out, and flash has to wait." | [clock.c](../../bsp/clock.c) arithmetic on the whiteboard; the boot log `SYSCLK=100000000 src=HSE` | "Why does SPI2 run at 12.5 MHz?" |
| 40-55 | E: who owns time | "FreeRTOS owns SysTick, the HAL gets TIM11, and before the scheduler starts, the HAL tick is frozen." | [hal_timebase_tim.c](../../bsp/hal_timebase_tim.c), [main.c:5-9](../../app/main.c#L5-L9), the BASEPRI timeline drawn | "What happens with `HAL_Delay(100)` right after `log_init()`?" |
| 55-65 | F: priorities | "Lower number, more urgent; nothing above the line at 5 may call FreeRTOS." | [FreeRTOSConfig.h:67-72](../../app/FreeRTOSConfig.h#L67-L72), the priority table (note 18 §7.3), the 4-line EXTI4 handler | "Someone sets USART1 to priority 3. What breaks?" |
| 65-75 | G: watchdog, syscalls, board, boot order | "The watchdog turns a hang into a reboot, and the reset flag tells you it happened." | [iwdg.c](../../bsp/iwdg.c), [board.c](../../bsp/board.c), the boot order table (note 18 §9) | "Why write the LED pin before making it an output?" |
| 75-80 | Break | | | |
| 80-90 | H1: JSON | "JSON out with a writer that cannot overflow, JSON in with a parser that copies nothing." | note 19 §1; `make test` live | "Why print 25.10 from the integer 2510?" |
| 90-97 | H2: the registry | "Two doors, one house: the registry is the house." | [registry.h:1-16](../../app/registry/registry.h#L1-L16), `run_get`, the key table | "Where do you add a new value so both doors can read it?" |
| 97-105 | H3: HTTP | "A request is text; the router turns it into a registry call." | `curl -i http://192.168.1.50/temp`, then the POST, then two error requests from note 19 §5.1 | "Why JSON → int → text → int for `POST /interval`?" |
| 105-115 | I: serial demo | "Same house, second door." | the frames in note 20 §4.2: `PING`, `GET temp`, `SET interval 5000`; then `curl /interval` shows 5000 | "Why does the checksum cover the unescaped bytes?" |
| 115-120 | Close | "Next time: a laptop can reboot this gateway. Find out why before we meet." | note 21's shop story, in two minutes; hand out the homework | — |

**If you run late:** shorten D and G (the notes cover them). Never cut the moment in block I where `curl` shows the value set over serial. That is the point of the session.

---

## 4. Live commands (copy them in advance)

```sh
make test                                                    # 10 suites, 1053 checks
curl -i http://192.168.1.50/temp
curl -i http://192.168.1.50/interval
curl -i -X POST http://192.168.1.50/interval -H 'Content-Type: application/json' -d '{"interval_ms":5000}'
curl -i -X POST http://192.168.1.50/interval -d '{"interval_ms":50}'       # 400 bad value
curl -i -X PUT  http://192.168.1.50/temp                                   # 405, Allow: GET
python3 tools/proto_frame.py GET S temp                      # -> $GET S 04 temp*52
python3 tools/http_trickle.py 192.168.1.50                   # the bug, for next session (note 21)
```

---

## 5. Homework for mentees

1. Decode words 0 and 1 of the vector table from your own build (note 18, homework 2).
2. Find the five biggest RAM users in the `.map` file.
3. Compute the checksum of `SET S 0D interval 5000` by hand (answer: `A2`).
4. Add a read-only registry key `uptime_s`; read it over HTTP and over serial.
5. Run `tools/http_trickle.py` against the board, watch the console, and explain the reboot (note 21, section 11). Do not read note 21 first.

## 6. Reading list (for you, then for them)

- Arm Cortex-M4 Devices Generic User Guide: exception model, vector table, BASEPRI, CPACR
- ST RM0383 (STM32F411): RCC, flash latency, IWDG, reset flags
- GNU ld manual: `MEMORY`, `SECTIONS`, `AT>`, `KEEP`, `/DISCARD/`
- FreeRTOS.org: "Running the RTOS on an ARM Cortex-M Core" (interrupt priorities)
- RFC 9110 / 9112 (HTTP), RFC 8259 (JSON)
- In the repo: [06](06-end-to-end-code-flow.md), [12](12-supervisor-task.md), [01](01-json-module.md), [02](02-serial-protocol.md), [low-level/app-registry.md](low-level/app-registry.md)

---

## 7. The next sessions

| Session | Topic | Material |
|---|---|---|
| 2 | **net** (lwIP, the tcpip thread, the ENC28J60 netif), **registry internals**, then the slow-client bug as the opening case | [05-lwip-architecture.md](05-lwip-architecture.md), [low-level/app-registry.md](low-level/app-registry.md), note 21 |
| 3 | **OTA** alone: download, store, signature check (309 host checks: test_ota 129, test_ota_http 77, test_ota_auth 103), plus bug 2 from note 21 (the OTA client cannot send its request) | [low-level/app-ota.md](low-level/app-ota.md), [../demos/ota.md](../demos/ota.md), note 21 §9 |
| 4 | **Port to the F767ZI**, as a mentee project | note 22 |

---

## 8. Answers to the two questions you asked

**Proto today?** Yes, as a 10-minute demo at the end (block I), not as a full lesson. It is the proof that the registry is shared. The full walkthrough fits session 2.

**F767ZI port?** Yes. Do it in two phases: the new board with the ENC28J60 first, then the on-chip Ethernet. Several F411 pins clash with the F767 board's Ethernet PHY, so the pin plan changes (note 22, section 3).

**SQLite?** Not on the F411: it does not fit. Possible later on the F767 as an optional module. Move storage to LittleFS first (note 23).

---

## 9. Content mapping (raw material for articles and chapters)

| Note | Article or chapter idea |
|---|---|
| 18 | "What your microcontroller does before `main()`" (a chapter; also 3-4 short posts: the vector table, `.data` vs `.bss`, the `HSE_VALUE` trap, the BASEPRI window) |
| 19 | "Two doors, one house: designing a command registry for embedded devices" |
| 20 | "A serial protocol you can type by hand" |
| 21 | "A laptop can reboot our gateway" and "The fix that compiled and would have broken everything" (two real correction stories) |
| 22 | "Porting a FreeRTOS + lwIP gateway from Cortex-M4 to Cortex-M7" (a series) |
| 23 | "The feature everyone asks for, and why we waited" |
