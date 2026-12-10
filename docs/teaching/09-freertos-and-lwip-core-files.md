# 09 — Core Files Breakdown: FreeRTOS & lwIP in Eco-Connect

This note captures the exact **core vs. optional vs. port/config files** for **FreeRTOS (V11.1.0)** and **lwIP (2.2.0)** as wired in [Makefile](../../Makefile).

---

## 1. FreeRTOS Core Files (`third_party/freertos/`, `app/`)

The FreeRTOS files in this repository fall into four groups ([Makefile L120–L129](../../Makefile#L120-L129)):

### 1.1 The 3 Core Kernel C Files
| File | Header(s) | Role |
|---|---|---|
| [tasks.c](../../third_party/freertos/tasks.c) | [task.h](../../third_party/freertos/include/task.h) | Task creation/deletion, `TCB_t`, ready/delayed/suspended lists, priority scheduling, `xTaskIncrementTick()`, `vTaskSwitchContext()`, critical sections, and direct-to-task notifications |
| [list.c](../../third_party/freertos/list.c) | [list.h](../../third_party/freertos/include/list.h) | Doubly-linked circular list (`List_t`, `ListItem_t`) backing all ready, delayed, and event lists |
| [queue.c](../../third_party/freertos/queue.c) | [queue.h](../../third_party/freertos/include/queue.h), [semphr.h](../../third_party/freertos/include/semphr.h) | Queues, binary/counting semaphores, and mutexes (with priority inheritance via `tasks.c`) |

### 1.2 Optional Kernel Feature Files Compiled in `SRC_RTOS`
- [timers.c](../../third_party/freertos/timers.c) ([timers.h](../../third_party/freertos/include/timers.h)) — Software timer daemon task (`Tmr Svc`, enabled by `configUSE_TIMERS = 1`; drives the sampling timer in `sensor_task.c`).
- [event_groups.c](../../third_party/freertos/event_groups.c) ([event_groups.h](../../third_party/freertos/include/event_groups.h)) — Compiled in `SRC_RTOS` (unused by `app/`, dropped by `--gc-sections`).
- [stream_buffer.c](../../third_party/freertos/stream_buffer.c) ([stream_buffer.h](../../third_party/freertos/include/stream_buffer.h)) — Compiled in `SRC_RTOS` (previously used for serial RX before `app/io/` replaced it with `io_mode_circ_buf.c`).
- *(Note: [croutine.c](../../third_party/freertos/croutine.c) exists in `third_party/freertos/` but is **not** compiled in `Makefile` because `configUSE_CO_ROUTINES = 0`.)*

### 1.3 Architecture Port & Heap Allocator
- [port.c](../../third_party/freertos/portable/GCC/ARM_CM4F/port.c) & [portmacro.h](../../third_party/freertos/portable/GCC/ARM_CM4F/portmacro.h) — GCC Cortex-M4F port (`SVC_Handler`, `PendSV_Handler`, `SysTick_Handler`, `BASEPRI` critical-section masking, hardware FPU save/restore, `CLZ`-optimized ready-priority selection).
- [heap_4.c](../../third_party/freertos/portable/MemMang/heap_4.c) — Coalescing dynamic heap (`16 KB` `ucHeap`), serving only lwIP's `sys_arch.c`, while all Eco-Connect objects are statically allocated.

### 1.4 Project Configuration, Hooks & Host-Test Stubs
- [FreeRTOSConfig.h](../../app/FreeRTOSConfig.h) — Master kernel settings (1000 Hz tick, 7 priorities, `configSUPPORT_STATIC_ALLOCATION = 1`, `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY = 5`, `INCLUDE_*` flags, CMSIS vector mappings).
- [rtos_hooks.c](../../app/rtos_hooks.c) — Fault hooks (`vApplicationStackOverflowHook`, `vApplicationMallocFailedHook`, `vAssertCalled`).
- [FreeRTOS.h](../../third_party/freertos/include/FreeRTOS.h) & [projdefs.h](../../third_party/freertos/include/projdefs.h) — Core kernel umbrella headers.
- [tests/stubs/freertos_stub.c](../../tests/stubs/freertos_stub.c) — Host-PC stand-ins for `tasks`/`queue`/`semphr` used by `make test` (`test_io`).

---

## 2. lwIP Core Files (`third_party/lwip/`, `middleware/lwip_port/`, `app/net/`)

The active lwIP files are wired in [Makefile L131–L142](../../Makefile#L131-L142) and configured by [lwipopts.h](../../middleware/lwip_port/lwipopts.h):

### 2.1 Stack Core, Memory & Timers (`third_party/lwip/src/core/`)
- [init.c](../../third_party/lwip/src/core/init.c) — `lwip_init()` and compile-time `lwipopts.h` sanity checks.
- [pbuf.c](../../third_party/lwip/src/core/pbuf.c) — Packet buffer (`pbuf`) allocation, chaining, and reference counting (`PBUF_POOL` for RX, `PBUF_RAM` for TX).
- [mem.c](../../third_party/lwip/src/core/mem.c) & [memp.c](../../third_party/lwip/src/core/memp.c) — Static heap (`ram_heap`, `MEM_SIZE = 10 KB`) and fixed-size memory pools (`PBUF_POOL`, PCBs, netconns, tcpip messages).
- [netif.c](../../third_party/lwip/src/core/netif.c) — Network interface registration, IPv4 address assignment, and link/status callbacks.
- [timeouts.c](../../third_party/lwip/src/core/timeouts.c) — Periodic protocol timers (ARP aging, TCP fast/slow timers, DHCP timers).
- [inet_chksum.c](../../third_party/lwip/src/core/inet_chksum.c) — Software IP/ICMP/UDP/TCP checksums (required because ENC28J60 has no hardware checksum offload).
- [ip.c](../../third_party/lwip/src/core/ip.c), [def.c](../../third_party/lwip/src/core/def.c), [sys.c](../../third_party/lwip/src/core/sys.c) — Common IP dispatch, byte-order helpers, and OS abstraction wrappers.

### 2.2 Active Protocol Files (`src/core/`, `src/core/ipv4/`, `src/netif/`)
- **Ethernet & ARP:** [ethernet.c](../../third_party/lwip/src/netif/ethernet.c) (`ethernet_input`), [etharp.c](../../third_party/lwip/src/core/ipv4/etharp.c) (`etharp_output`, ARP table).
- **IPv4 & ICMP:** [ip4.c](../../third_party/lwip/src/core/ipv4/ip4.c), [ip4_addr.c](../../third_party/lwip/src/core/ipv4/ip4_addr.c), [icmp.c](../../third_party/lwip/src/core/ipv4/icmp.c) (`ping` replies).
- **TCP:** [tcp.c](../../third_party/lwip/src/core/tcp.c), [tcp_in.c](../../third_party/lwip/src/core/tcp_in.c), [tcp_out.c](../../third_party/lwip/src/core/tcp_out.c) (powers HTTP, `tcp_echo`, MQTT, OTA).
- **UDP & DHCP:** [udp.c](../../third_party/lwip/src/core/udp.c), [dhcp.c](../../third_party/lwip/src/core/ipv4/dhcp.c) (active when built with `make DHCP=1`).
- *(Note: `src/core/ipv6/` is **not** in `SRC_LWIP` in `Makefile`. Files like `dns.c`, `raw.c`, `igmp.c`, `autoip.c`, `ip4_frag.c`, and `sockets.c` are matched by the `Makefile` wildcard, but compile out via `#if` because their flags in `lwipopts.h` are `0`.)*

### 2.3 Threading & Sequential `netconn` API (`third_party/lwip/src/api/`)
Enabled via `NO_SYS = 0` and `LWIP_NETCONN = 1` (`LWIP_SOCKET = 0`):
- [tcpip.c](../../third_party/lwip/src/api/tcpip.c) — Runs the `tcpip` thread, processes incoming packets (`tcpip_input`) and API/timer callbacks (`tcpip_try_callback`).
- [api_lib.c](../../third_party/lwip/src/api/api_lib.c) & [api_msg.c](../../third_party/lwip/src/api/api_msg.c) — Blocking `netconn_*` API (`netconn_new/bind/listen/accept/recv/write/close/delete`).
- [netbuf.c](../../third_party/lwip/src/api/netbuf.c) & [err.c](../../third_party/lwip/src/api/err.c) — `netbuf` wrapper around `pbuf`s and `err_t` helpers.

### 2.4 FreeRTOS OS Port (`third_party/lwip/contrib/ports/freertos/`)
- [sys_arch.c](../../third_party/lwip/contrib/ports/freertos/sys_arch.c) & [sys_arch.h](../../third_party/lwip/contrib/ports/freertos/include/arch/sys_arch.h) — Maps lwIP threads, mailboxes, semaphores, recursive mutexes, and `LOCK_TCPIP_CORE()` onto FreeRTOS APIs.

### 2.5 Eco-Connect Configuration, Driver Glue & Bring-Up (`middleware/lwip_port/`, `app/net/`)
- [lwipopts.h](../../middleware/lwip_port/lwipopts.h) — Stack sizing, `NO_SYS = 0`, `LWIP_TCPIP_CORE_LOCKING = 1`, `LWIP_NETCONN = 1`, `LWIP_SOCKET = 0`, software checksums.
- [arch/cc.h](../../middleware/lwip_port/arch/cc.h) & [port_misc.c](../../middleware/lwip_port/port_misc.c) — Compiler/endianness settings, `LWIP_PLATFORM_ASSERT`, and custom `LWIP_RAND()`.
- [ethernetif_enc28j60.c](../../middleware/lwip_port/ethernetif_enc28j60.c) & [.h](../../middleware/lwip_port/ethernetif_enc28j60.h) — `netif` driver (`enc_rx` thread, `low_level_input`, `low_level_output`, link-up/down updates) using [enc28j60.c](../../drivers/enc28j60/enc28j60.c) over `/SPI2/`.
- [net_init.c](../../app/net/net_init.c) & [.h](../../app/net/net_init.h) — Calls `tcpip_init()`, registers `enc_netif`, configures static IP (`192.168.1.50`) or DHCP, and posts `GW_EV_LINK_UP`/`DOWN` to the FSM.
