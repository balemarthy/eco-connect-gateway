# RFC Map: lwIP 2.2.0 on the Eco-Connect Gateway

**Claim this file supports:** a TCP/IP stack that fits in a few tens of KB is not "TCP/IP minus a few features". It is a deliberate set of choices about which RFC rules to follow, which to bend, and which to drop. This map lists those choices layer by layer, so each later article can say exactly where the RFC and the code agree and where they do not.

| | |
|---|---|
| Verified on | 2026-12-19 |
| Stack | lwIP 2.2.0, vendored unmodified in [third_party/lwip/](../../third_party/lwip/) |
| Build options | [middleware/lwip_port/lwipopts.h](../../middleware/lwip_port/lwipopts.h) (plus defaults from `opt.h`) |
| RFC texts | read from rfc-editor.org (9293, 791, 792, 768, 826, 1122, 5681, 6298, 3465) |
| Not done | nothing here was run on hardware; behaviour claims come from reading source and RFC text |

---

## 1. What This Build Turns On

| Feature | Option | Value | Where set |
|---|---|---|---|
| IPv4 | `LWIP_IPV4` | 1 | lwipopts.h |
| IPv6 | `LWIP_IPV6` | **0** | lwipopts.h |
| Ethernet / ARP | `LWIP_ETHERNET`, `LWIP_ARP` | 1, 1 (`ARP_TABLE_SIZE` 8, `ARP_QUEUEING` 1) | lwipopts.h |
| ICMP | `LWIP_ICMP` | 1 | lwipopts.h |
| UDP | `LWIP_UDP` | 1 (`MEMP_NUM_UDP_PCB` 4) | lwipopts.h |
| TCP | `LWIP_TCP` | 1 (`MEMP_NUM_TCP_PCB` 4, `_LISTEN` 2, `MEMP_NUM_TCP_SEG` 16) | lwipopts.h |
| DHCP | `LWIP_DHCP` | 1 compiled, but **started only with `make DHCP=1`** (`NET_USE_DHCP`, default 0) | lwipopts.h, [Makefile](../../Makefile), [net_init.c](../../app/net/net_init.c) |
| Link-local, DNS, IGMP, raw sockets | `LWIP_AUTOIP`, `LWIP_DNS`, `LWIP_IGMP`, `LWIP_RAW` | **0, 0, 0, 0** | lwipopts.h |
| IP reassembly / fragmentation | `IP_REASSEMBLY`, `IP_FRAG` | **0, 0** | lwipopts.h |
| TCP MSS / window / send buffer | `TCP_MSS`, `TCP_WND`, `TCP_SND_BUF` | 1460, 2 x MSS = **2920 B**, 2 x MSS | lwipopts.h |
| TCP keep-alive | `LWIP_TCP_KEEPALIVE` | 0 | lwipopts.h |
| TCP window scaling, timestamps, SACK | `LWIP_WND_SCALE`, `LWIP_TCP_TIMESTAMPS`, `LWIP_TCP_SACK_OUT` | 0, 0, 0 (lwIP defaults) | [opt.h](../../third_party/lwip/src/include/lwip/opt.h) lines 1310, 1481, 1520 |
| Out-of-order queue | `TCP_QUEUE_OOSEQ` | = `LWIP_TCP`, so on (default) | opt.h line 1303 |
| Checksums | `CHECKSUM_GEN_*`, `CHECKSUM_CHECK_*` | all 1: **computed and verified in software** | lwipopts.h |
| API | `LWIP_NETCONN` / `LWIP_SOCKET` | 1 / 0 | lwipopts.h |

The [Makefile](../../Makefile) compiles every file under `src/core/`, `src/core/ipv4/`, `src/api/` and `src/netif/ethernet.c`. Files for disabled features (`dns.c`, `igmp.c`, `autoip.c`, ...) are still in the build but compile to nothing.

---

## 2. The Map, Layer by Layer

Reading guide: **RFC** = the specification and section; **lwIP** = file and function (line numbers at this commit); **Status** = on, off, or partial in this build.

### 2.1 Link layer: Ethernet and the driver

| | |
|---|---|
| Spec | Ethernet II framing (IEEE 802.3 / DIX), no RFC for the frame itself |
| lwIP | `ethernet_input` in [netif/ethernet.c:81](../../third_party/lwip/src/netif/ethernet.c#L81) hands frames up by EtherType: IPv4 to `ip4_input` ([ethernet.c:186](../../third_party/lwip/src/netif/ethernet.c#L186)), ARP to `etharp_input` ([ethernet.c:205](../../third_party/lwip/src/netif/ethernet.c#L205)) |
| This firmware | the ENC28J60 driver [ethernetif_enc28j60.c](../../middleware/lwip_port/ethernetif_enc28j60.c) passes received frames to `tcpip_input`; `netif_add` is at [net_init.c:59](../../app/net/net_init.c#L59) |
| Status | on |

### 2.2 ARP: RFC 826

| | |
|---|---|
| RFC | **RFC 826** (no numbered sections; the algorithm is headed "Packet Reception") |
| lwIP | `etharp_input` [etharp.c:642](../../third_party/lwip/src/core/ipv4/etharp.c#L642) (its comment at line 655 quotes "RFC 826 'Packet Reception'"), `etharp_output` [etharp.c:792](../../third_party/lwip/src/core/ipv4/etharp.c#L792), `etharp_query` [etharp.c:934](../../third_party/lwip/src/core/ipv4/etharp.c#L934) |
| Also cited | RFC 3220 (gratuitous ARP), RFC 3927 (link-local ARP rules) |
| Build | table of **8 entries**; packets waiting for an ARP reply are queued (`ARP_QUEUEING` 1) |
| Status | on |

### 2.3 IPv4: RFC 791 and RFC 1122

| | |
|---|---|
| RFC | **RFC 791** (header §3.1, discussion §3.2, functions §2.3); **RFC 1122** §3.2.1 (IP host requirements) and §3.3.2 (reassembly) |
| lwIP | `ip4_input` [ip4.c:460](../../third_party/lwip/src/core/ipv4/ip4.c#L460), `ip4_output_if` [ip4.c:821](../../third_party/lwip/src/core/ipv4/ip4.c#L821), `ip4_route` [ip4.c:152](../../third_party/lwip/src/core/ipv4/ip4.c#L152) |
| Cited in code | RFC 791 about `ip_id` (ip4.c:817); RFC 1122 §3.2.1.3 (source address rules, ip4.c:628, 632); RFC 3927 (link-local, ip4.c:292, 433) |
| Fragments | `ip4_input` checks the fragment bits; with `IP_REASSEMBLY` 0 it **logs and drops** the packet ([ip4.c:670-684](../../third_party/lwip/src/core/ipv4/ip4.c#L670-L684)). `ip4_reass` ([ip4_frag.c:503](../../third_party/lwip/src/core/ipv4/ip4_frag.c#L503)) and `ip4_frag` ([ip4_frag.c:740](../../third_party/lwip/src/core/ipv4/ip4_frag.c#L740)) are compiled out |
| Status | on, **without fragmentation or reassembly** (see section 4) |

### 2.4 ICMP: RFC 792

| | |
|---|---|
| RFC | **RFC 792** (Echo/Echo Reply message; Destination Unreachable); RFC 1122 §3.2.2 (ICMP host requirements) |
| lwIP | `icmp_input` [icmp.c:80](../../third_party/lwip/src/core/ipv4/icmp.c#L80): an Echo Request (`ICMP_ECHO`, line 117) is turned into an Echo Reply (`ICMP_ER`, line 215), which is why `ping` works. `icmp_dest_unreach` [icmp.c:308](../../third_party/lwip/src/core/ipv4/icmp.c#L308) builds Destination Unreachable |
| Status | on |

### 2.5 UDP: RFC 768

| | |
|---|---|
| RFC | **RFC 768**. The whole specification is about 5.9 KB of plain text. For comparison, RFC 9293 (TCP) is about 264 KB. |
| lwIP | `udp_input` [udp.c:194](../../third_party/lwip/src/core/udp.c#L194), `udp_sendto_if_src` [udp.c:699](../../third_party/lwip/src/core/udp.c#L699) |
| Cited in code | RFC 3828 (UDP-Lite), udp.c lines 4, 340, 344, 811, 1234 |
| What RFC 768 says | checksum is the one's complement sum over a **pseudo header** (source, destination, protocol, length) plus the UDP header and data; a computed checksum of zero is transmitted as all ones |
| Build | `CHECKSUM_CHECK_UDP` 1 (verified in software); **4 UDP PCBs**, and DHCP uses one of them: [dhcp.c:279](../../third_party/lwip/src/core/ipv4/dhcp.c#L279) `udp_new`, bound to the DHCP client port at [dhcp.c:288](../../third_party/lwip/src/core/ipv4/dhcp.c#L288) |
| Status | on |

### 2.6 Internet checksum: RFC 1071

| | |
|---|---|
| RFC | **RFC 1071** (cited in [inet_chksum.c:77](../../third_party/lwip/src/core/inet_chksum.c#L77)) |
| lwIP | `inet_chksum_pseudo` [inet_chksum.c:310](../../third_party/lwip/src/core/inet_chksum.c#L310), `ip_chksum_pseudo` [inet_chksum.c:379](../../third_party/lwip/src/core/inet_chksum.c#L379) |
| Used by | IPv4 header, ICMP, UDP and TCP, all computed and checked by the CPU in this build |

### 2.7 DHCP: RFC 2131 and RFC 2132

| | |
|---|---|
| RFC | **RFC 2131** (protocol), **RFC 2132** (options); RFC 5227 (address conflict detection) referenced at [dhcp.c:388](../../third_party/lwip/src/core/ipv4/dhcp.c#L388) |
| lwIP | `dhcp_start` [dhcp.c:810](../../third_party/lwip/src/core/ipv4/dhcp.c#L810), `dhcp_recv` [dhcp.c:1762](../../third_party/lwip/src/core/ipv4/dhcp.c#L1762); the file header (line 9) states compliance with both RFCs, and comments mark two places that differ slightly from RFC 2131 (dhcp.c:624, 650) |
| Status | compiled; **runs only in `DHCP=1` builds** |

### 2.8 TCP: RFC 9293, section by section

This is the densest map. RFC 9293 (August 2022) is the current TCP specification.

| RFC 9293 | Topic | lwIP location | This build |
|---|---|---|---|
| §3.3.2 | State machine overview | `tcp_process` [tcp_in.c:791](../../third_party/lwip/src/core/tcp_in.c#L791) (per-state handling) | on |
| §3.4.1 | Initial sequence number | `tcp_next_iss` [tcp.c:2225](../../third_party/lwip/src/core/tcp.c#L2225) | **predictable** (section 4) |
| §3.5 | Establishing a connection | `tcp_listen_input` [tcp_in.c:630](../../third_party/lwip/src/core/tcp_in.c#L630) (passive), `tcp_connect` [tcp.c:1071](../../third_party/lwip/src/core/tcp.c#L1071) (active) | on |
| §3.5.3 | Reset processing | RFC 5961 §3.2 logic at [tcp_in.c:819-820](../../third_party/lwip/src/core/tcp_in.c#L819-L820) (comment names CVE-2004-0230 RST spoofing); `tcp_rst` [tcp_out.c:2034](../../third_party/lwip/src/core/tcp_out.c#L2034) | on |
| §3.6 | Closing, TIME-WAIT | `tcp_timewait_input` [tcp_in.c:742](../../third_party/lwip/src/core/tcp_in.c#L742) (cites RFC 1337, line 744); `TCP_MSL` 60 000 ms ([tcp_priv.h:134](../../third_party/lwip/src/include/lwip/priv/tcp_priv.h#L134)); `TCP_FIN_WAIT_TIMEOUT` 20 000 ms | on |
| §3.7.1 | Maximum segment size | `TCP_MSS` 1460; comment citing RFC 1122 §4.2.2.6 at [tcp.c:2297](../../third_party/lwip/src/core/tcp.c#L2297) | on |
| §3.8.1 | Retransmission timeout | smoothed RTT and variance (`sa`, `sv`) updated in `tcp_receive` [tcp_in.c:1359-1366](../../third_party/lwip/src/core/tcp_in.c#L1359-L1366); initial RTO `LWIP_TCP_RTO_TIME` 3000 ms ([opt.h:1357](../../third_party/lwip/src/include/lwip/opt.h#L1357)); RTO unit = `TCP_SLOW_INTERVAL` 500 ms. RFC 9293 §3.8.1 defers the algorithm to RFC 6298 | on |
| §3.8.2 | Congestion control | slow start / congestion avoidance with RFC 3465 refinements ([tcp_in.c:1267, 1272](../../third_party/lwip/src/core/tcp_in.c#L1267)); RFC 5681 cited at [tcp.c:1913](../../third_party/lwip/src/core/tcp.c#L1913); initial cwnd comment still says RFC 2581 ([tcp_in.c:68](../../third_party/lwip/src/core/tcp_in.c#L68)) | on |
| §3.8.3 | Connection failures | `TCP_MAXRTX` 12, `TCP_SYNMAXRTX` 6 ([opt.h:1288, 1295](../../third_party/lwip/src/include/lwip/opt.h#L1288)), applied in `tcp_slowtmr` [tcp.c:1232-1235](../../third_party/lwip/src/core/tcp.c#L1232-L1235) | on |
| §3.8.4 | Keep-alives | `LWIP_TCP_KEEPALIVE` 0 | **off** (allowed, see section 4) |
| §3.8.6 | Managing the window | `TCP_WND` = 2 x MSS = **2 920 B**; no window scaling (RFC 7323) | on, **small** |
| §3.10.7 | SEGMENT ARRIVES | `tcp_input` [tcp_in.c:118](../../third_party/lwip/src/core/tcp_in.c#L118) finds the PCB, then calls `tcp_process` / `tcp_listen_input` / `tcp_timewait_input`; the comment at [tcp_in.c:745](../../third_party/lwip/src/core/tcp_in.c#L745) cites "RFC 793 3.9" | on |
| §3.10.8 | Timeouts | `tcp_slowtmr` [tcp.c:1196](../../third_party/lwip/src/core/tcp.c#L1196); `TCP_TMR_INTERVAL` 250 ms, slow timer every 500 ms ([tcp_priv.h:117, 125](../../third_party/lwip/src/include/lwip/priv/tcp_priv.h#L117)) | on |
| (output) | Sending segments | `tcp_output` [tcp_out.c:1241](../../third_party/lwip/src/core/tcp_out.c#L1241), `tcp_rexmit_rto` [tcp_out.c:1711](../../third_party/lwip/src/core/tcp_out.c#L1711) | on |

Options that are **not** in this build: selective acknowledgment (RFC 2018, `LWIP_TCP_SACK_OUT` 0), window scaling and timestamps (RFC 7323, both 0). Out-of-order segments are still queued (`TCP_QUEUE_OOSEQ`).

Resource limits that shape behaviour: **4 TCP PCBs and 2 listen PCBs**, 16 segments in the pool (`MEMP_NUM_TCP_SEG`), and a listen backlog of 1 (`TCP_LISTEN_BACKLOG` 1). When a PCB is needed and none is free, `tcp_alloc` first reclaims the oldest TIME-WAIT PCB (`tcp_kill_timewait` [tcp.c:1788](../../third_party/lwip/src/core/tcp.c#L1788), called at tcp.c:1851).

---

## 3. RFCs the lwIP Source Cites That Are No Longer the Current Spec

| Cited in lwIP | What happened | Use instead |
|---|---|---|
| **RFC 793** (TCP, 1981), tcp_in.c:745, 1377 | Obsoleted by **RFC 9293** (Aug 2022). Its header reads "Obsoletes: 793, 879, 2873, 6093, 6429, 6528, 6691"; it updates 1011, 1122 and 5961 | RFC 9293 |
| "RFC 793 **3.9** Event Processing, Segment Arrives" | The section was **renumbered**: in RFC 9293 it is **§3.10.7 SEGMENT ARRIVES** (Event Processing is §3.10) | RFC 9293 §3.10.7 |
| **RFC 2581** (congestion control), tcp_in.c:68 | Obsoleted by **RFC 5681** (its header: "Obsoletes: 2581") | RFC 5681 |
| **RFC 6528** (ISN generation), cited once in the lwIP tree | Folded into RFC 9293 (it appears in the obsoletes list above) | RFC 9293 §3.4.1 |
| RFC 3465 (appropriate byte counting) | Category: Experimental, still referenced by lwIP and by RFC 5681 | read as background |
| RFC 1122 (Host Requirements) | Not obsoleted; **updated by RFC 9293** and by RFC 6298 (RTO) | RFC 1122 plus those updates |

---

## 4. Where This Build Deviates From the RFCs

Each row is a candidate article or post.

| # | Deviation | Rule | Evidence in this build | Consequence |
|---|---|---|---|---|
| 1 | **No IP reassembly** | RFC 1122 §3.3.2: "The IP layer **MUST** implement reassembly of IP datagrams" (and the reassembly size must be at least 576 bytes) | `IP_REASSEMBLY` 0, `IP_FRAG` 0; fragments dropped at [ip4.c:682-684](../../third_party/lwip/src/core/ipv4/ip4.c#L682) | Any datagram that arrives fragmented is silently lost (a log line only if debug is on). TCP is unaffected because MSS 1460 plus 40 bytes of headers fits a 1500-byte Ethernet frame. A UDP payload above about 1472 bytes cannot be exchanged. A deliberate RAM trade, and a clear violation of a MUST. |
| 2 | **Predictable initial sequence number** | RFC 9293 §3.4.1: ISN generator must be clock-driven (MUST-8) and SHOULD be `M + F(local/remote IP and port, secret key)`, with F not computable from outside | `tcp_next_iss` ([tcp.c:2225](../../third_party/lwip/src/core/tcp.c#L2225)): without `LWIP_HOOK_TCP_ISN` it computes `iss = 6510; iss += tcp_ticks;`. The source marks it `/* XXX */`. A search of `middleware/`, `app/`, `bsp/` finds **no `LWIP_HOOK_TCP_ISN`**, so this default is what runs | It meets the clock rule but not the secret-key recommendation. An off-path attacker who can guess the sequence can inject into a connection. The proper fix needs a secret, which needs entropy, and the STM32F411 has no hardware RNG. This is the same gap that blocks TLS (see the mbedTLS plan). |
| 3 | **Tiny receive window** | RFC 9293 §3.8.6 (window management); RFC 7323 adds scaling | `TCP_WND` = 2 920 B, `LWIP_WND_SCALE` 0 | Throughput per connection is capped near `window / RTT`. Example: with a 10 ms round trip, 2 920 B / 0.010 s = 292 KB/s (about 2.3 Mbit/s). The 10 Mbit half-duplex ENC28J60 is the other limit. |
| 4 | **Keep-alives off** | RFC 1122 §4.2.3.6: keep-alives are optional (MAY); if present they MUST default to off | `LWIP_TCP_KEEPALIVE` 0 | Compliant. A dead peer is found only by retransmission failure (`TCP_MAXRTX` 12 attempts, which takes minutes) or by an application-level timeout. |
| 5 | **Few connections** | no RFC limit | 4 TCP PCBs, 2 listen PCBs, `TCP_LISTEN_BACKLOG` 1 | At most 4 concurrent connections, TIME-WAIT included; TIME-WAIT PCBs are reclaimed oldest first when a new connection needs one |
| 6 | **No SACK, no timestamps** | RFC 2018, RFC 7323 (optional options) | both 0 | Lost segments are recovered by retransmission timeout and duplicate ACKs only; no round-trip measurement by timestamps |
| 7 | **All checksums in software** | RFC 1071 / 768 / 9293 | every `CHECKSUM_*` option 1 | Costs CPU per packet on a 100 MHz Cortex-M4F, but needs no hardware offload |

---

## 5. RFCs Still to Read (per article)

| RFC | Needed for | Note |
|---|---|---|
| **6298** | the retransmission timer article | updated RFC 1122; obsoletes RFC 2988 |
| **5681** | congestion control article | obsoletes RFC 2581 |
| **5961** | blind in-window attacks (RST handling) | updated by RFC 9293 |
| **1337** | TIME-WAIT assassination hazards | cited at tcp_in.c:744 |
| **7323** | window scaling and timestamps | absent here; explains what the build gives up |
| **2018** | SACK | absent here |
| **1071** | the Internet checksum article | short |
| **4443 / 4861 / 4862** and IPv6 | not in this build | skip for now |

---

## 6. Post Seeds From This Map

1. **"RFC 793 has been obsolete since 2022, and the stack on my board still quotes it."** (section 3; and "3.9 became 3.10.7" is a good detail)
2. **"My TCP/IP stack breaks a MUST on purpose."** (deviation 1: no IP reassembly)
3. **"The TCP sequence numbers on this board are predictable. Fixing it needs random numbers the chip does not have."** (deviation 2; bridges into the entropy and mbedTLS story)
4. **"UDP's spec is 6 KB. TCP's is 264 KB."** (section 2.5; then show what UDP still needs in real code)
5. **"A 2.9 KB window caps a TCP connection at about 2.3 Mbit/s on a 10 ms path."** (deviation 3, with the arithmetic)
6. **"Where does `ping` live in your firmware?"** (the 20-line path from `icmp_input` to Echo Reply)
7. **"Four TCP connections is a design decision, not a limitation."** (deviation 5 and the memory budget)

---

## 7. Verification Log

What was checked, and how:

- RFC 9293 header ("Obsoletes", "Updates") and its table of contents (§3.4.1, §3.5, §3.6, §3.7.1, §3.8.1-3.8.6, §3.10.7, §3.10.8) read from the downloaded RFC text.
- RFC 9293 §3.4.1 read in full: MUST-8, SHLD-1 and MUST-9 are quoted accurately above.
- RFC 1122 §3.3.2 and §4.2.3.6 read in full; RFC 5681 and RFC 6298 headers read; RFC 3465 category read.
- RFC 768's checksum paragraph read; RFC 826 "Packet Reception" located.
- lwIP source: every function name and line number above was located with `grep` against third_party/lwip; option values come from lwipopts.h and opt.h; the build compiles all of `core`, `core/ipv4`, `api` and `netif/ethernet.c` (Makefile).
- `LWIP_HOOK_TCP_ISN` searched in `middleware/`, `app/`, `bsp/`: not found.

Not verified:

- No run on hardware. In particular, the claim that fragmented packets are dropped comes from reading `ip4_input`, not from sending a fragmented packet at the board.
- Line numbers will drift if lwIP is upgraded; function names are the stable key.
- The 292 KB/s figure is arithmetic from an assumed 10 ms round trip, not a measurement.
- RFC 3220 and RFC 3927 are named because lwIP's comments name them; their current status was not checked.
- The mapping from ENC28J60 frames to `tcpip_input` is from the driver header comment ([ethernetif_enc28j60.c](../../middleware/lwip_port/ethernetif_enc28j60.c), line 4).
