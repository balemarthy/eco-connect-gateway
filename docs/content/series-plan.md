# Article Series Plan (Substack first, then Medium)

| | |
|---|---|
| Owner | Vamsi |
| Written | 2026-12-23 |
| Status | proposal; edit the "Converted" column as articles go out |
| Cadence | one article a week, about six months for the whole series |

The order is set by what builds the audience, not by commit order. Steps 00-05 (blinky, clocks, logging, SPI) are left out of the series: plenty of free versions already exist, so they would set the series apart least. They become a free beginner appendix or lead magnet.

**Status key:** *ready* = a verified source exists, conversion only. *half* = a source exists but needs a review or a short write-up. *to write* = no source yet. *evidence* = much stronger with a capture or video from the board.

## Part 0: opening pieces (weeks 1-2)

Standalone, easy to share, each points to the series.

| # | Working title | Source | Status | Converted |
|---|---|---|---|---|
| 1 | The one-line bug that resets your board every few days | [12-supervisor-task.md](../teaching/12-supervisor-task.md) section 3, [test_supervisor.c](../../tests/test_supervisor.c) | ready (13 of 24 checks fail on the old code) | |
| 2 | A task function runs once: what really happens above `for (;;)` | [10](../teaching/10-task-function-lifecycle.md), [11](../teaching/11-task-function-lifecycle-generic.md) | ready | |

## Part 1: how a sensor reading reaches the network

| # | Working title | Source | Status | Converted |
|---|---|---|---|---|
| 3 | One reading, end to end: the map of a real RTOS gateway | [06](../teaching/06-end-to-end-code-flow.md) | ready | |
| 4 | Inside FreeRTOS `tasks.c`: TCBs, ready lists, the tick | [07](../teaching/07-freertos-tasks-generic.md) | ready (long; can be split in two) | |
| 5 | The FreeRTOS APIs a real project actually uses | [08](../teaching/08-freertos-eco-connect-apis.md) | ready | |
| 6 | A queue is also a mutex: how FreeRTOS builds semaphores | [14](../teaching/14-queue-as-semaphore-and-mutex.md) | half: written by another tool, review first | |
| 7 | Watchdog done right: supervising every task, not just the main loop | [12](../teaching/12-supervisor-task.md), [step 17](../steps/17-fsm-watchdog.md) | ready | |
| 8 | Flash is not a disk: NOR rules, FatFs and what `f_sync` really writes | [13](../teaching/13-storage-task.md) | ready (keep the "unverified" label on the wear figure) | |

## Part 2: firmware without malloc (the testing angle)

| # | Working title | Source | Status | Converted |
|---|---|---|---|---|
| 9 | JSON with no heap | [01](../teaching/01-json-module.md) | ready | |
| 10 | Framing a serial protocol you can trust | [02](../teaching/02-serial-protocol.md) | ready | |
| 11 | One command table for UART, HTTP and everything after | [step 13](../steps/13-registry.md), [low-level/app-registry.md](../teaching/low-level/app-registry.md) | half: needs a short write-up | |
| 12 | An IO layer in the style of FreeRTOS+IO | [03](../teaching/03-app-io-module.md) | ready | |
| 13 | Testing firmware on your laptop: about 1,050 checks, no board | [tests/](../../tests/) | to write | |
| 14 | Vendoring third-party code without losing control | [04](../teaching/04-third-party-libraries.md) | ready | |

## Part 3: TCP/IP in 128 KB (lwIP checked against the RFCs)

Article sources 1-5 from the [content README](README.md) plan; all cite [rfc-map.md](rfc-map.md).

| # | Working title | Source | Status | Converted |
|---|---|---|---|---|
| 15 | lwIP from the inside: the tcpip thread, pbufs, netconn | [05](../teaching/05-lwip-architecture.md), [09](../teaching/09-freertos-and-lwip-core-files.md) | ready | |
| 16 | Life of one packet: ENC28J60 to `netconn_accept` | article source 1 | to write; evidence (packet capture) | |
| 17 | TCP in a small stack: RFC 9293 next to `tcp_process` | article source 2, rfc-map section 2.8 | to write | |
| 18 | UDP and ARP: the protocols nobody explains | article source 3 | to write | |
| 19 | The RFC "MUST" we break on purpose (IP reassembly) | article source 4, rfc-map section 4 | to write | |
| 20 | Predictable TCP sequence numbers, and why entropy matters | article source 5 | to write; leads into Part 4 | |

## Part 4: secure OTA on a Cortex-M4

| # | Working title | Source | Status | Converted |
|---|---|---|---|---|
| 21 | OTA over HTTP Range, and why CRC32 is not security | [demos/ota.md](../demos/ota.md), [architecture-design.md](../architecture-design.md) section 6 | ready | |
| 22 | Signed firmware updates in 22 KB of flash with Mbed TLS 4 | [demos/ota.md](../demos/ota.md) "Signed images", commit `e9815e2` | ready; evidence (a 60 s board demo: genuine accepted, tampered rejected) | |
| 23 | The RAM figure I got wrong, and how to measure crypto cost honestly | pool sweep (fails at 8192 B, works from 8704 B on the host), stack call graph (1164 B) | to write; the story is ready | |
| 24 | What signing does not give you: rollback, secure boot, keys | after the anti-rollback header exists | blocked on code | |

[15-mbedtls-phase1-plan.md](../teaching/15-mbedtls-phase1-plan.md) is superseded and is not a source for any article.

## Counts

- ready: 14 (1-5, 7-10, 12, 14, 15, 21, 22)
- half: 2 (6, 11)
- to write: 8 (13, 16-20, 23), plus 24 once the code exists
- needs board evidence: 16 and 22

## Audiences and the book

- Parts 0-2 bring in mentees and students. Parts 3-4 bring in companies (freelance work).
- Parts 1-4 become Parts I-IV of a book (working title "Build a Networked RTOS Gateway"); steps 00-05 become a beginner appendix or lead magnet.

## Publishing rules

- Publish on Substack first, then bring the post into Medium with its import tool, which points search engines back to the Substack original.
- Link code with permanent links pinned to a commit (press `y` on a GitHub file page), never `blob/main/...#L<n>`: line numbers move.
- Articles should link to a public companion repo of MIT-licensed pieces, not to this repo (see [release/README.md](../release/README.md)).
