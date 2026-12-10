# 05 — Walkthrough: lwIP Architecture in Eco-Connect

## Session Goal
Introduce trainees to **lwIP 2.2.0** (Lightweight IP) and explain how Eco-Connect integrates it with FreeRTOS (`NO_SYS = 0`), how `pbuf`s move Ethernet frames between the ENC28J60 and TCP/IP without extra copies, why `enc_rx` has higher priority than `tcpip`, and how application tasks (`http_server`, `tcp_echo`, `mqtt_demo`) use the sequential **`netconn` API**.

---

## 1. Files to Open During the Walkthrough

| File | Role |
|---|---|
| [lwipopts.h](../../middleware/lwip_port/lwipopts.h) | All lwIP stack sizing, threading, protocol, and checksum options |
| [arch/cc.h](../../middleware/lwip_port/arch/cc.h) & [port_misc.c](../../middleware/lwip_port/port_misc.c) | Compiler/endianness (`LITTLE_ENDIAN`), `LWIP_PLATFORM_ASSERT`, `LWIP_RAND()` |
| [ethernetif_enc28j60.h](../../middleware/lwip_port/ethernetif_enc28j60.h) / [ethernetif_enc28j60.c](../../middleware/lwip_port/ethernetif_enc28j60.c) | `netif` driver bridging lwIP to `drivers/enc28j60/` (`enc_rx` task, `low_level_input`, `low_level_output`) |
| [net_init.h](../../app/net/net_init.h) / [net_init.c](../../app/net/net_init.c) | `tcpip_init()`, `netif_add()`, static IP vs `DHCP=1`, link/status callbacks |
| [http_server.c](../../app/http/http_server.c) | Real consumer of lwIP `netconn` + `netbuf` API |
| [08-lwip-core.md](../steps/08-lwip-core.md) & [09-netif.md](../steps/09-netif.md) | Step-by-step bring-up notes |

---

## 2. Core Architectural Concept: Single-Threaded Stack Core (`NO_SYS = 0`)

lwIP's core protocols (ARP, IPv4, ICMP, UDP, TCP, DHCP) are **not thread-safe** on their own. To run safely in a multi-task RTOS:

1. **One thread owns the stack: `tcpip` (`TCPIP_THREAD_PRIO = 4`, stack `2048` B)**
   - Started by `tcpip_init(tcpip_ready, NULL)` in `net_init.c`.
   - Processes incoming packets from `TCPIP_MBOX_SIZE` (8), runs periodic TCP/ARP/DHCP timers, and handles API actions.
2. **How other threads talk to the `tcpip` thread safely:**
   - **Packet RX (`enc_rx` $\rightarrow$ `tcpip`):** `netif->input(p, netif)` is set to **`tcpip_input`** (in `net_init.c` line 59). `tcpip_input` wraps the `pbuf` in a message and posts it to the `tcpip` mailbox (`LWIP_TCPIP_CORE_LOCKING_INPUT = 0`).
   - **API calls (`http` / `mqtt` / `tcp_echo` $\rightarrow$ `tcpip`):** Configured with **`LWIP_TCPIP_CORE_LOCKING = 1`**, so `netconn_*` calls can acquire the core lock mutex directly instead of bouncing every small operation through the mailbox—saving context switches.
   - **Link up/down notifications (`ethernetif_enc28j60.c` line 91):** `set_link()` wraps `netif_set_link_up()` / `netif_set_link_down()` in `LOCK_TCPIP_CORE()` / `UNLOCK_TCPIP_CORE()`.

---

## 3. End-to-End Packet & Thread Architecture

```mermaid
flowchart LR
    subgraph HW["Hardware & Driver"]
        EXTI4["EXTI4 ISR<br/>(ENC28J60 INT, prio 6)"]
        ENC["ENC28J60 Chip<br/>6.5 KB RX FIFO on /SPI2/"]
    end

    subgraph RX_PATH["Receive Path"]
        ENCRX["enc_rx task (prio 5)<br/>ethernetif_enc28j60.c"]
        POOL[("PBUF_POOL<br/>10 x 1536 B static")]
    end

    subgraph CORE["lwIP Core"]
        MBOX["tcpip mbox (8)"]
        TCPIP["tcpip thread (prio 4)<br/>ARP / IPv4 / ICMP / UDP / TCP / DHCP"]
        MEMHEAP[("ram_heap (MEM_SIZE)<br/>10 KB static")]
    end

    subgraph APP["Application Tasks"]
        HTTP["http task (prio 2)<br/>netconn :80"]
        DEMO["tcp_echo / mqtt (optional)<br/>netconn"]
    end

    EXTI4 -- "ulTaskNotifyGiveFromISR" --> ENCRX
    ENCRX -- "enc28j60_rx_begin/read/end<br/>(acquires /SPI2/ mutex)" --> ENC
    ENCRX -- "pbuf_alloc(PBUF_POOL)" --> POOL
    ENCRX -- "tcpip_input(p, netif)" --> MBOX --> TCPIP
    TCPIP -- "etharp_output -> low_level_output" --> ENC
    TCPIP -- "PBUF_RAM for TX" --> MEMHEAP
    TCPIP <-->|"netconn / recvmbox"| HTTP
    TCPIP <-->|"netconn / recvmbox"| DEMO
```

### Why `enc_rx` (prio 5) > `tcpip` (prio 4) > `http` (prio 2)?
- **No SPI inside ISRs!** `EXTI4` cannot take the `/SPI2/` FreeRTOS mutex, so `EXTI4` only sends a task notification to `enc_rx`.
- The ENC28J60 has only ~6.5 KB of internal RX FIFO. Running `enc_rx` at priority 5 lets it drain frames into our 15 KB `PBUF_POOL` immediately before the chip drops packets.
- **50 ms polling safety net (`NET_RX_POLL_MS = 50U`):** `enc_rx` wakes on `EXTI4` *or* every 50 ms and loops `while (low_level_input(netif))` checking `EPKTCNT` (because ENC28J60's `PKTIF` flag can be unreliable). A missed edge costs at most 50 ms of latency, never a stuck receiver.

---

## 4. `pbuf` Memory Model (Zero-Bounce-Buffer Streaming)

Explain lwIP's `pbuf` (packet buffer) chain concept—the heart of lwIP memory efficiency:
- **`PBUF_POOL` (RX):** `PBUF_POOL_SIZE = 10` $\times$ `PBUF_POOL_BUFSIZE = 1536 B` ($\approx 15.5\text{ KB}$ static in `.bss`). Each received Ethernet frame is read **directly from SPI into the `pbuf` payload(s)** (`for (q = p; q != NULL; q = q->next) enc28j60_rx_read(q->payload, q->len);`)—no intermediate 1.5 KB bounce buffer!
- **`PBUF_RAM` (TX / TCP segments):** Allocated from `MEM_SIZE = 10 KB` (`ram_heap` static array). `low_level_output()` walks the `pbuf` chain (`q->next`) and streams each segment straight to the ENC28J60 TX buffer over SPI.
- **If `PBUF_POOL` is empty:** `low_level_input()` increments `stats.rx_no_pbuf`, still calls `enc28j60_rx_end()` to advance the chip's RX read pointer (critical so the chip doesn't stall!), and drops the frame cleanly.

---

## 5. Choosing an lwIP API: Raw vs `netconn` vs BSD Sockets

lwIP offers three APIs. Show trainees why Eco-Connect configures:
```c
#define LWIP_NETCONN 1
#define LWIP_SOCKET  0
```
1. **Raw Callback API:** Runs directly inside the `tcpip` thread via callbacks (`tcp_recv`, `tcp_sent`). Zero thread/mailbox overhead, but harder to read/write multi-step blocking protocols.
2. **Sequential `netconn` API (Our Choice):** Lets `http_server.c`, `tcp_echo.c`, and `mqtt_transport_lwip.c` use clean, linear blocking calls (`netconn_new`, `netconn_bind`, `netconn_listen`, `netconn_accept`, `netconn_recv`, `netconn_write`, `netconn_close`, `netconn_delete`) while avoiding the file-descriptor table overhead of BSD sockets (`LWIP_SOCKET = 0`).
3. **Timeout Integration with Supervisor:** `LWIP_SO_RCVTIMEO = 1` allows `netconn_set_recvtimeout(listener, 1000)` in `http_server.c`, so `netconn_accept()` returns every 1 s even with no clients and `http_task` calls `sup_checkin(sup_id)`.

---

## 6. Key `lwipopts.h` & Port Details to Highlight

1. **Software Checksums (`CHECKSUM_GEN_* = 1`, `CHECKSUM_CHECK_* = 1`):**
   - Unlike STM32F407/F429 internal MACs, the external ENC28J60 has **no hardware IP/TCP/UDP/ICMP checksum offload**, so lwIP must compute and verify all checksums in software.
2. **Custom `LWIP_RAND()` ([port_misc.c](../../middleware/lwip_port/port_misc.c)):**
   - Uses a `xorshift32` seeded from the STM32 unique ID (`HAL_GetUIDw0..2`) + `SysTick->VAL` instead of newlib `rand()`, because newlib `rand()` allocates internal state on the C heap on first call.
3. **Static vs `heap_4` Footprint ([memory-budget.md](../memory-budget.md)):**
   - **Static lwIP `.bss` (~28.4 KB):** `PBUF_POOL` (~15.5 KB) + `ram_heap` (~10.3 KB) + PCB/NETCONN/TCPIP_MSG pools (~2.6 KB). Sized for 4 `TCP_PCB`s and 2 `TCP_PCB_LISTEN` (HTTP :80 + optional `tcp_echo` :7).
   - **FreeRTOS `heap_4` (~3.5 KB steady state):** `tcpip` thread stack/TCB, mailboxes (`TCPIP_MBOX`, `ACCEPTMBOX`, `RECVMBOX`), and per-connection semaphores created/freed on `netconn_new` / `netconn_delete`.
4. **Static IP vs DHCP (`net_init.c`):**
   - Default (`DHCP=0`): `192.168.1.50/24`, gateway `192.168.1.1`.
   - `make DHCP=1`: starts with `0.0.0.0`, calls `dhcp_start(&enc_netif)`. Link callback (`netif_set_link_up`) triggers DHCP renewal automatically when a cable is plugged in.

---

## 7. Live Trace Exercise for Trainees

Trace two packets on the whiteboard using the exact functions in the codebase:
1. **`ping 192.168.1.50`:**
   `EXTI4` $\rightarrow$ `enc_rx` $\rightarrow$ `low_level_input()` $\rightarrow$ `pbuf_alloc(PBUF_POOL)` $\rightarrow$ `tcpip_input()` $\rightarrow$ `tcpip` thread $\rightarrow$ `ethernet_input()` $\rightarrow$ ARP/ICMP reply $\rightarrow$ `etharp_output()` $\rightarrow$ `low_level_output()` $\rightarrow$ `/SPI2/` $\rightarrow$ ENC28J60 TX.
2. **`curl http://192.168.1.50/temp`:**
   Same RX path $\rightarrow$ TCP PCB match $\rightarrow$ posted to `http` task's `recvmbox` $\rightarrow$ `netconn_recv()` in `http_server.c` $\rightarrow$ `http_parse_request()` $\rightarrow$ `http_route()` $\rightarrow$ `registry_get("temp")` $\rightarrow$ `json_reading_members()` $\rightarrow$ `netconn_write()` $\rightarrow$ `tcpip` $\rightarrow$ `low_level_output()`.
