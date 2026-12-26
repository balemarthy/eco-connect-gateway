# Eco-Connect Gateway: Project Plan

| | |
|---|---|
| Owner | Vamsi |
| Written | 2026-12-19 |
| Status | draft for review; nothing below is scheduled yet |
| Based on | the repo at `main` plus the planning discussion in this session; every "state of the repo" fact was checked against the files |

---

## 1. Purpose

One repository, three jobs:

| Job | Audience | What they need from the repo |
|---|---|---|
| **Teach** | mentees at different levels and in different domains | a clear reading path, small modules, exercises with contracts and tests, no hidden magic |
| **Portfolio and pitch (as a freelancer)** | engineering managers and CTOs who might hire a freelance embedded engineer | proof of capability: tests that pass, measured budgets, a security story, clean architecture, honest limits |
| **Content source** | LinkedIn readers and Substack subscribers | verified, citable material in [docs/content/](content/) that posts can be written from |

The design rule that serves all three: **a module is small, has a written contract, has a host test, has a doc, and has a row in the memory budget.** If a piece cannot show those four things, it is not finished.

---

## 2. Positioning as a Freelancer

The repo should answer the question a client silently asks: *"Can this person solve my problem, and how would I know?"*

### 2.1 Capability claims and the evidence that backs them

| Claim a client cares about | Evidence in the repo today | Gap |
|---|---|---|
| Designs RTOS firmware with a clean architecture | FreeRTOS tasks with static allocation, supervisor and watchdog, architecture doc ([architecture-design.md](architecture-design.md)) | needs a one-page summary and diagram at the top of the README |
| Makes code testable | pure-C modules built both for the MCU and on the host; host test suites (`make test`) | no CI, so nobody sees the tests pass |
| Understands networking at protocol level | lwIP integration, RFC map, TCP/UDP/ARP notes | evidence is documentation, not yet a measured result (throughput, latency, memory) |
| Knows security basics | OTA with CRC32, plus ECDSA P-256 signed images (`OTA_VERIFY=signed`, Mbed TLS 4.1.2, 103 host checks) | not yet run on the board; no anti-rollback or secure boot |
| Respects constraints | [memory-budget.md](memory-budget.md) with per-owner RAM table | the budget should be re-measured after each change and linked from the README |
| Communicates well | teaching notes 01-15, content files | needs one client-facing case study |
| Works with third-party code responsibly | `third_party/` held unmodified, versions listed | root `LICENSE` (all rights reserved) added 2026-12-19; released bits get MIT, see [release/README.md](release/README.md) |

### 2.2 Services this could support (proposal, for you to edit)

These are ideas to test against what clients ask you for. They are not commitments.

| Offer | Backed by |
|---|---|
| Firmware architecture review (RTOS tasking, supervision, memory) | supervisor, storage and architecture docs |
| Secure OTA design and implementation | OTA demo, signed-image track |
| Networking bring-up and stack tuning (lwIP and FreeRTOS) | RFC map, lwIP config, memory budget |
| Test infrastructure for embedded C (host builds, mocks, CI) | `tests/`, pure-C split |
| Team training and mentoring | `docs/teaching/`, tracks |

### 2.3 Freelancer rules for this repo

- **No client IP, ever.** The repo contains only code and material you own or that is permissively licensed and credited.
- **Be honest about limits.** Several docs already say "not measured", "mentee task", "open". Keep that habit: clients trust a repo that names its own gaps.
- **Every claim has a pointer.** A number gets a measurement; a design claim gets a file.

---

## 3. State of the Repo (verified 2026-12-19)

| Area | State |
|---|---|
| Firmware | FreeRTOS V11.1.0, lwIP 2.2.0 (netconn, IPv4 only), FatFs, coreMQTT; STM32F411RE with ENC28J60 and a W25Q flash |
| Demos | `DEMO=tcp_echo`, `mqtt`, `plusio`, `ota` (compile-time switch) |
| Host tests | `tests/`: FSM, HTTP, IO, JSON, OTA, OTA HTTP, registry, serial protocol (per the teaching README: 73, 51 and 394 checks in three of the suites) |
| Docs | architecture, IO layer, memory budget, steps 00-18, demo notes, teaching notes 01-15, content (RFC map) |
| Git | 38 commits on `main` at the last check; `docs/teaching/` was pushed to GitHub in this session |
| CI | workflow written 2026-12-24 (host tests + 8 ARM build variants), **not yet on GitHub**: the push token lacks the `workflow` scope |
| License | root [LICENSE](../LICENSE): all rights reserved (private repo); released bits carry MIT ([release/](release/README.md)). **Confirm the name in the copyright line.** |

### 3.1 Known open items (each found by reading the code)

| # | Item | Where | Severity |
|---|---|---|---|
| 1 | W25Q data path (`w25q_read`, `w25q_page_program`, `w25q_sector_erase`) is a mentee task. Until it is written, `f_mount` fails and the storage task logs "no media". | [w25q.c](../drivers/w25q/w25q.c) | blocks the file log and the FatFs OTA store |
| 2 | ~~Supervisor false stall~~ **fixed 2026-12-23**: a check-in landing after `now` was sampled made `now - last` wrap. Now `sup_window_missed()` treats a `last` ahead of `now` as fresh; `tests/test_supervisor.c` fails 13 of 24 checks on the old code and passes on the new. Not reproduced on the board. | [sup_window.h](../app/core/sup_window.h) | closed |
| 3 | Flash wear: every `f_sync` rewrites the data and directory sectors. At the default 2 s sample and 16 lines per sync, the directory sector reaches 100 000 erases in about 37 days (assumes the typical datasheet endurance; **unverified**). | [storage_task.c](../app/storage/storage_task.c) | medium once item 1 is done |
| 4 | ~~OTA authenticity~~ **signature check done 2026-12-23** (`make DEMO=ota OTA_VERIFY=signed`). Still open: anti-rollback (signed version header), secure boot, key rotation; pool and stack not measured on the Cortex-M. | [demos/ota.md](demos/ota.md) | medium |
| 5 | TCP initial sequence numbers are predictable (no `LWIP_HOOK_TCP_ISN`), and IP reassembly is off (a deliberate break of an RFC 1122 MUST). | [rfc-map.md](content/rfc-map.md) | low as a defect, high as article material |
| 6 | Hardware evidence for the IO layer is open: "compiled and host-tested only". | [architecture-design.md, section 6](architecture-design.md) | medium for credibility |
| 7 | Files from another tool, committed 2026-12-23 with status banners: `app/mbedtls/mbedtls_config.h` (unused), note 15 (superseded), note 14 (not yet reviewed). | `docs/teaching/` | low |
| 8 | **Slow HTTP client resets the board** (found 2026-12-26 by reading the code): the HTTP task checks in only after `accept`, and each `netconn_recv` gets a fresh 3 s timeout, so a client sending one byte every ~2.5 s keeps `serve()` busy past the 8 s supervisor window; the supervisor stops feeding the IWDG. Fixed on branch `fix/http-deadline-netconn-write` (`fc140d0`: total 5 s deadline, check-in after the read, 1 s send timeout); built for 6 variants, host tests pass; not merged, not run on a board ([note 24](teaching/24-the-fix-in-plain-words-and-reading-order.md)). | [21-bug-slow-http-client-resets-the-board.md](teaching/21-bug-slow-http-client-resets-the-board.md), [patch](teaching/patches/21-http-deadline-and-netconn-write.diff) | high (anyone on the LAN can reboot the gateway) |
| 9 | **`netconn_write()` after `netconn_set_sendtimeout()` returns `ERR_VAL` and sends nothing** (lwIP 2.2.0 `api_lib.c`; shown on the host 2026-12-26): every echo in `DEMO=tcp_echo` and every OTA download request in `ota_http.c` fail. Fixed on the same branch and commit (`netconn_write_partly` / `netconn_write_vectors_partly` with a byte-count check); built; not merged, not run on a board. | [tcp_echo.c](../app/demos/tcp_echo.c), [ota_http.c](../app/ota/ota_http.c), note 21 section 9 | high for the OTA demo and the echo demo |

---

## 4. Workstreams

Effort is relative: **S** = a session or two, **M** = several sessions, **L** = a project of its own.

### 4.1 WS1: Portfolio readiness (do first, cheapest return)

| Item | Done when | Effort |
|---|---|---|
| Licence: root `LICENSE` (all rights reserved) plus an MIT template for released bits | **done 2026-12-19**; confirm the copyright name | S |
| Public release manifest and export script (allowlist, fresh history, checks) per [release/README.md](release/README.md) | first bit released from a clean export | S to M |
| Check whether the GitHub repo was ever public and set it private | visibility confirmed; anything that was public is treated as public | S |
| CI on GitHub Actions: `make test` on every push, ARM build per variant | **workflow written 2026-12-24, not pushed** (token needs `workflow` scope); badge once green | S to M |
| README as a pitch page: what it is, the architecture picture, the numbers (flash, RAM, test counts), links to evidence | a stranger understands the project in two minutes | S |
| Fix the supervisor race with a host test (open item 2) | **done 2026-12-23** (13 of 24 checks fail on the old code, all pass after) | S |
| Evidence ledger: one page listing each claim, the artefact that proves it, and its status (host-tested, built, on hardware) | every README claim has a row | S |
| Client-facing case study ("a watchdog-supervised gateway, with the numbers") | one page, no jargon dump | S |
| Re-measure and publish the memory budget per release | `memory-budget.md` matches the current build | S |
| Hardware evidence: logic-analyser or console captures for the IO layer and the flash driver | linked from the ledger | M |

### 4.2 WS2: Security (mbedTLS), reordered

The earlier plan was SHA-256, then TLS. The recommended order puts authenticity before transport security, and the allocator before anything that needs a heap:

| Stage | Content | Why this order | Effort |
|---|---|---|---|
| **1A** | SHA-256 wrapper, host tests against known vectors (**done 2026-12-23**, via PSA `psa_hash_*`) | smallest step, no heap | S |
| **1B** | `MEMORY_BUFFER_ALLOC` static allocator (**done 2026-12-23**: 12 KB pool; verify fails at 8192 B and works from 8704 B on the host; the library's peak counter reads low) | needed by every later stage; gives the real RAM number | S |
| **1C** | **ECDSA P-256 signature verification of the OTA image**, public key in the firmware (**done 2026-12-23**, Mbed TLS 4.1.2 rather than 3.6; verify needs no RNG, confirmed: an external-RNG stub that refuses is enough). +22.4 KB flash, +14.8 KB RAM | real authenticity | M |
| **2A/2B** | TLS 1.2 over `netconn` (PSK first, then ECDHE-ECDSA with X.509) | only after a measured RAM peak. 128 KB minus 90 216 B is about 40.8 KB free, about 35.9 KB with `DEMO=mqtt`; a full ECDHE-ECDSA handshake is likely to need most of it | L |

Corrections to carry into the existing draft notes:

- The F411 does have an RTC peripheral; what is missing is a **time source** (see SNTP in WS3). Without time, certificate dates are not checked.
- "Fits cleanly" is a hypothesis until `mbedtls_memory_buffer_alloc_max_get()` reports a peak.
- `MBEDTLS_SSL_IN_CONTENT_LEN 2048` will reject a broker record larger than that unless the peer negotiates a smaller size; test against the real broker.
- Entropy: a lab-only `mbedtls_hardware_poll()` must be loudly labelled. It is not a production random source. It also decides whether the TCP initial sequence number can ever be fixed.

### 4.3 WS3: Application protocols

Order chosen for value and unblocking:

| Order | Protocol | Transport | Value | Effort | Notes |
|---|---|---|---|---|---|
| 1 | **SNTP** | UDP | real timestamps; unblocks TLS date checks; smallest real UDP app | S | lwIP's header `sntp.h` is vendored; the apps' sources are not and must be added unmodified |
| 2 | **TFTP** | UDP | second OTA transport; reliability rebuilt over UDP vs TCP | S to M | `tftp_client.h` and `tftp_server.h` are vendored (headers only) |
| 3 | **Modbus/TCP** | TCP | industrial track; registry maps onto holding registers | S to M | not an RFC; the framing is simple |
| 4 | **CoAP** (RFC 7252) | UDP | IoT track beside MQTT | M | needs a library |
| 5 | **DoIP + UDS** | UDP discovery, TCP data | automotive track; uses both transports | M | ISO 13400 is paywalled |
| article only | **FTP** | TCP, two connections | explains control vs data connections | n/a | lwIP has none; plaintext; do not build |

### 4.4 WS4: Tracks for mentees (domains)

A **track** is a document under `docs/tracks/<domain>.md` plus an optional `DEMO=` build. The shared core stays common to everyone: task model, IO layer, JSON, registry, supervisor, storage. Each track adds:

1. a reading path through existing notes,
2. one protocol or driver to implement against a written contract (the W25Q "mentee task" pattern),
3. a host test that stays red until it works,
4. an evidence item (a capture or console log).

| Track | Builds on | Adds | Mentee mission |
|---|---|---|---|
| **IoT** | MQTT, OTA, JSON | SNTP, signed OTA, TLS, CoAP | signed firmware update with a rollback story |
| **Automotive** | FSM, supervisor, framed serial protocol | CAN (external controller on SPI2; as I recall the F411 has no CAN peripheral, **check the datasheet**), UDS, DoIP | read a diagnostic value over UDS from a PC tool |
| **Industrial / IIoT** | HTTP, serial link, registry | Modbus RTU and TCP, RS-485 | map the registry to Modbus registers |
| **Medical devices** | watchdog, FSM, storage log | alarm state machine, tamper-evident log, traceability table | requirements-to-tests table for an alarm FSM (documentation discipline, not a compliance claim) |
| **Smart energy / metering** | sensor task, storage | interval logging, M-Bus or Modbus, log integrity | an interval log that survives power loss |
| **Building automation** | UDP and TCP stack | device discovery (mDNS, BACnet/IP-style) | discover a device on the LAN |

### 4.5 WS5: Content (source files in `docs/content/`)

| Item | State |
|---|---|
| `README.md` with the file shape and rules | done |
| `rfc-map.md` | done, verified 2026-12-19 |
| Article source 1: life of one packet (ENC28J60 to `netconn_accept`) | next; teaching notes 05 and 06 already cover most |
| Article source 2: TCP in a small stack (RFC 9293 §3.10.7 vs `tcp_process`) | queued |
| Article source 3: UDP and ARP | queued |
| Article source 4: the MUST we break on purpose (IP reassembly) | queued; from the RFC map |
| Article source 5: the predictable ISN and why it needs entropy | queued; bridges to WS2 |
| Article source 6: flash and FatFs (why 16 lines per sync) | queued; material exists in teaching note 13 |
| Article source 7: signed OTA | after WS2 stage 1C |

Each file follows the shape in the content README: claim, RFC, lwIP, firmware evidence, deviation, raw hooks, verification log. Final posts are written from these in your voice.

### 4.6 WS6: IEEE 802.15 (stretch track)

Detailed research: [research/802-15-feasibility.md](research/802-15-feasibility.md). Summary:

- lwIP has a 6LoWPAN netif (IPv6 only) and a **radio-less ZEP tunnel** for testing; this repo has the headers but not the sources, and IPv6 is off.
- Three realistic routes: a ZEP lab (no hardware), a Thread network co-processor over UART/SPI, or a native SPI transceiver with a MAC driver (most expensive).
- Recommendation: content first (RFC 4944 and RFC 6282 against `lowpan6.c`), then a ZEP experiment on a host build to measure IPv6 cost, then a co-processor when a client or track needs real radio. Do this **after** WS1 to WS3.

### 4.7 WS7: Teaching delivery

- Keep `docs/teaching/` as the numbered reading path; add each new module note with its own number.
- Every mentee task ships with a contract, a failing host test, and an evidence item.
- Add a "levels" page: Level 1 reads and builds (tasks, queues, IO), Level 2 integrates (lwIP, storage), Level 3 extends (a track mission).

---

## 5. Decisions Needed

| # | Decision | Options | My lean |
|---|---|---|---|
| 5.1 | Repo licence | **decided:** simple licence. Root = all rights reserved (private); released bits = MIT, added at release time | done |
| 5.2 | Public or private repo | **changed 2026-12-24:** the repo is public (checked: GitHub answers 200 without login) and stays public; all rights reserved; reuse bits still get MIT | done; see [teaching/16](teaching/16-content-and-ecosystem-plan.md) D1 |
| 5.3 | Next build task | SNTP, or signed OTA stage 1A, or WS1 hygiene | WS1 (CI and licence) first because it is cheap and makes everything else visible, then SNTP |
| 5.4 | 802.15 | content only, ZEP experiment, or hardware | content only until WS1 to WS3 are done. **Accepted:** 6LoWPAN needs IPv6 in lwIP, and that cost must be measured first. |
| 5.5 | Which track first | IoT, Automotive, Industrial | IoT, because most of its pieces already exist |

---

## 6. Suggested Sequence

1. **WS1 hygiene:** (licence done) CI, README pitch page, supervisor fix with a test, evidence ledger, release manifest.
2. **WS3 SNTP**, then **WS2 stages 1A and 1B**.
3. **WS2 stage 1C** (signed OTA), then the signed-OTA article source.
4. **WS3 TFTP**, then the IoT track write-up.
5. Content articles 1 to 3 in parallel with steps 2 to 4.
6. **Tracks** for Industrial (Modbus/TCP) and Automotive (UDS) as time allows.
7. **WS6** only when a client conversation asks for it.

---

## 7. Risks

| Risk | Impact | Mitigation |
|---|---|---|
| RAM runs out when TLS or IPv6 is added | blocks WS2 stage 2 and WS6 | measure with the static allocator before committing; apply the savings listed in the memory budget (about 10 to 14 KB) |
| Hardware-dependent claims (flash, radio) are not demonstrated | weak portfolio claims | label host-tested versus board-tested in the evidence ledger; finish the W25Q data path |
| Scope creep from the breadth of domains | nothing finished | tracks are optional add-ons; one track at a time; WS1 first |
| Docs drift from code (line numbers, counts) | credibility | refer to function names; refresh numbers when releasing |
| Using another tool's output unreviewed | wrong claims in notes | review before committing (items 7 and 4.2) |
| Client IP leaking into the repo | legal exposure | rule 2.3: never |

---

## 8. Decisions Already Made

- Content lives in `docs/content/` in this repo.
- The RFC map came first; every later article cites it.
- RFCs are read from rfc-editor.org and cited by number and section, not copied into the repo.
- FTP is an article topic only; SNTP and TFTP are the first protocols to add.
- mbedTLS follows the reordered path in 4.2.
- 802.15 is researched and parked as a stretch track (4.6); 6LoWPAN needs IPv6, accepted.
- ~~The master repo stays private~~ (changed 2026-12-24): the repo is public, all rights reserved; bits for reuse are still released under MIT through an allowlist export ([release/README.md](release/README.md)).
- Content, products, channels and the FreeRTOS ecosystem series are logged in [teaching/16-content-and-ecosystem-plan.md](teaching/16-content-and-ecosystem-plan.md) (2026-12-24).
- Licence: root all rights reserved; released bits MIT (2026-12-19).
