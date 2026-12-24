# 16 — Content Engine and FreeRTOS Ecosystem Plan (decisions log)

| | |
|---|---|
| Owner | Vamsi |
| Logged | 2026-12-24 |
| Scope | everything planned in the sessions of 2026-12-19 to 2026-12-24: products, channels, the FreeRTOS ecosystem series, Doxygen, repos, and what this repo still needs |
| Status | living document; update the "Decisions" and "Next actions" tables as things change |

This note is the single place that records **what we decided, why, and what comes next**. The detailed plans it points to stay where they are: [project-plan.md](../project-plan.md) (engineering workstreams) and [content/series-plan.md](../content/series-plan.md) (the article sequence for this repo).

---

## 1. Decisions

| # | Decision | Date | Notes |
|---|---|---|---|
| D1 | **This repo stays public.** All rights reserved; reading grants no licence. Parts released for reuse get MIT ([release/README.md](../release/README.md)). | 2026-12-24 | Replaces the earlier "private master" decision (project plan 5.2). Reason: few people will find it, and if they do, that is fine. `LICENSE` and `README.md` updated to match. |
| D2 | **The new ecosystem repo is public** too (`freertos-ecosystem`, name to confirm). | 2026-12-23 | Everything in it is MIT upstream code plus our notes. |
| D3 | **Channel order:** Substack first, then Medium (imported, so search engines credit Substack), then YouTube, then short-form content. | 2026-12-24 | |
| D4 | **Bulk creation, daily release.** Material is produced in batches; publishing happens one piece a day. | 2026-12-24 | Replaces the earlier "one topic per day" working plan. |
| D5 | **Claude prepares raw material only.** Vamsi's tools turn it into Substack and Medium articles and books. | 2026-12-24 | Raw material = verified notes in the format of section 6. |
| D6 | **The first Substack series is plain FreeRTOS, then the FreeRTOS-Plus ecosystem.** The eco-connect sequence ([series-plan.md](../content/series-plan.md)) follows when the series reaches this repo. | 2026-12-24 | |
| D7 | **Books in English, Hindi, Telugu and Kannada**, one per library family, completed before the ecosystem code repo is presented. | 2026-12-24 | |
| D8 | **Courses:** some libraries become free YouTube courses (example: FreeRTOS+CLI), some paid Udemy courses (example: lwIP). The split per library is still open. | 2026-12-24 | |
| D9 | **Doxygen documentation of FreeRTOS and FreeRTOS-Plus is ongoing,** done together with the notes, never as a separate project (section 7). | 2026-12-24 | |
| D10 | **This repo is not turned into a pitch page yet.** It first needs board flashing and testing (section 9). | 2026-12-24 | README corrected for facts only. |
| D11 | **Every module becomes five outputs:** article source, LinkedIn post and carousel, Substack issue, short video, book chapter. | 2026-12-24 | All of it is proof for freelancing and for the coaching business. |

---

## 2. Stories: the rule we write by

Honest corrections are the strongest stories this material has, because engineers can check them. Real ones from these sessions:

| Story | What happened | Where it is recorded |
|---|---|---|
| The RAM figure I got wrong | The library's own peak counter suggested about 4 KB for the crypto pool. Verify actually fails at 8192 B and works from 8704 B on a 64-bit host, so the pool was set to 12 KB. | [demos/ota.md](../demos/ota.md), commit `e9815e2` |
| The bug that resets the board every few days | The supervisor's `now - last` wrapped when a task checked in after `now` was sampled. Found by reading code; the new test fails 13 of 24 checks on the old code. | [12-supervisor-task.md](12-supervisor-task.md), commit `3826664` |
| "Fits cleanly" was a guess | A draft claimed TLS fits in RAM; nobody had measured it. With signed OTA, about 22 KB of RAM is left. | [15](15-mbedtls-phase1-plan.md) banner, project plan 4.2 |
| "No RTC" vs "no time source" | The F411 has an RTC; what it lacks is a source of real time, which TLS certificate checks need. | project plan 4.2 |
| The plan that changed library versions | Phase 1 was written for Mbed TLS 3.6; we shipped on 4.1.2 LTS because 3.6 support ends sooner. | [15](15-mbedtls-phase1-plan.md) banner, [app/mbedtls/README.md](../../app/mbedtls/README.md) |

**Working rule (recommended):** a story presented as something that happened, to Vamsi, a client or a mentee, must have happened. Teaching scenarios are welcome ("picture a team that ships this timer code...") and are written as scenarios, not as events. Reason: the material is offered as **proof** for freelancing and coaching, and an invented incident that a reader or client can disprove damages exactly that proof.

---

## 3. Products and channels

```mermaid
flowchart LR
    SRC["Raw material<br/>(verified notes, examples,<br/>Doxygen pages)"] --> SUB["Substack issue"]
    SUB --> MED["Medium (import)"]
    SRC --> LI["LinkedIn post + carousel"]
    SRC --> VID["Short video / YouTube"]
    SRC --> BOOK["Book chapter<br/>EN, HI, TE, KN"]
    BOOK --> COURSE["Course<br/>YouTube (free) or Udemy (paid)"]
    SUB & LI & VID & BOOK & COURSE --> PROOF["Proof for freelancing<br/>and embedded coaching"]
```

| Library family | Book | Course (proposal, open) |
|---|---|---|
| FreeRTOS kernel | yes | to decide |
| FreeRTOS+CLI | yes | free YouTube course (example given by Vamsi) |
| FreeRTOS+TCP | yes | to decide |
| FreeRTOS core libraries (coreJSON, coreMQTT, ...) | yes | to decide |
| lwIP | yes | paid Udemy course (example given by Vamsi) |
| FatFs | yes | to decide |

---

## 4. The FreeRTOS ecosystem as it is today (verified)

Checked on freertos.org and GitHub on 2026-12-23. Sources: [LTS libraries page](https://freertos.org/Documentation/03-Libraries/01-Library-overview/03-LTS-libraries/01-LTS-libraries) (last updated 29 April 2026), [all libraries page](https://www.freertos.org/Documentation/03-Libraries/01-Library-overview/01-All-libraries), FreeRTOS forum threads on +IO, the GitHub API for repo sizes.

**Current LTS: 202604.00**, maintained at least until 30 April 2028. Previous: 202406.05.

| Group | Library | Version / status | Note |
|---|---|---|---|
| Kernel | FreeRTOS Kernel | **11.3.0** (LTS) | this repo has 11.1.0; 11.2.0 came out on 4 March 2025 |
| Plus | FreeRTOS-Plus-TCP | 4.4.1 (LTS) | |
| Plus | FreeRTOS-Plus-CLI | maintained, not LTS | no repo of its own (GitHub API: not found); it ships inside the main FreeRTOS repo |
| Plus | FreeRTOS-Plus-IO | **deprecated** | forum, 2021: "common IO libraries are preferred"; forum, 2026: the old demo download link is dead; successor `aws/common-io-basic`. This repo's `app/io` copies its API style. |
| Labs | FreeRTOS-Plus-FAT | Labs ("limited support") | repo `FreeRTOS/Lab-Project-FreeRTOS-FAT` |
| Labs | FreeRTOS-Plus-POSIX, MCUBoot, LoRaWAN | Labs | MCUBoot links to secure boot after our signed OTA |
| Core | coreMQTT | **5.0.2** (LTS) | major update from v2; migration guide exists. This repo has v2.3.1+. |
| Core | coreJSON 3.3.1, coreHTTP 3.1.3, coreSNTP **2.0.0**, corePKCS11 3.6.4, backoffAlgorithm 1.4.2, Cellular Interface 1.4.2 | LTS | coreSNTP also had a major update |
| Core | coreMQTT Agent, Transport Interface | listed, not in the LTS table | the Transport Interface is the idea that ties the core libraries together |
| AWS IoT | Device Shadow 1.4.2, Jobs **2.0.1**, Device Defender 1.4.1, Fleet Provisioning 1.2.2, SigV4 1.3.1, MQTT File Streams 1.2.0 | LTS | Jobs had a major update. The older **AWS IoT OTA** library is **not** in the 202604 LTS list. |

Repo sizes (GitHub API, history included): `FreeRTOS/FreeRTOS` about 131 MB, `FreeRTOS-Kernel` about 128 MB, `FreeRTOS-Plus-TCP` about 17 MB, `coreMQTT` about 7.6 MB, `coreJSON` about 0.8 MB, `Lab-Project-FreeRTOS-FAT` about 0.7 MB, `FreeRTOS-LTS` 72 KB (submodule index only). Conclusion: pin versions as submodules; do not fork.

Ready-made articles from this table: coreMQTT v2 to v5, kernel 11.1 to 11.3, "FreeRTOS+IO: retired, and what replaced it".

---

## 5. Series order

| Order | Series | Content |
|---|---|---|
| A | **Plain FreeRTOS (kernel internals)** | shape of the kernel; tasks and scheduler (TCB, `list.c`, ready/delayed lists, tick wraparound and the overflow list); queues, semaphores, mutexes, priority inheritance; task notifications, stream and message buffers; timers and the daemon task, event groups; heap_1 to heap_5, static allocation, stack-overflow checks, `configASSERT`, runtime stats; the Cortex-M4 port (PendSV, SVC, SysTick, BASEPRI, `configMAX_SYSCALL_INTERRUPT_PRIORITY`). Later: SMP, MPU, tickless idle. |
| B | **FreeRTOS-Plus** | +TCP, +CLI, +FAT, +POSIX, the +IO story |
| C | **FreeRTOS core** | Transport Interface first, then coreJSON, coreMQTT and the Agent, coreHTTP, coreSNTP, corePKCS11, backoffAlgorithm |
| D | **AWS IoT** | Device Shadow, Jobs, MQTT File Streams, then MCUBoot (secure boot) |
| E | **lwIP and FatFs** | as comparison series: "+TCP vs lwIP", "+FAT vs FatFs", with eco-connect as the real product |
| F | **eco-connect-gateway** | the sequence in [series-plan.md](../content/series-plan.md); its Part 1 (kernel topics) folds into series A |

### Batches for series A (bulk creation)

The earlier day-by-day plan becomes seven batches. Each batch produces a note, a laptop example and a Doxygen file (section 7).

| Batch | Topic | Doxygen file(s) | Existing notes to reuse |
|---|---|---|---|
| A1 | shape of the kernel, first host build, 11.1 to 11.3 changes | `Doxyfile`, main page, module map | [09](09-freertos-and-lwip-core-files.md) |
| A2 | tasks and the scheduler | `list.c`, core of `tasks.c` | [07](07-freertos-tasks-generic.md), [10](10-task-function-lifecycle.md), [11](11-task-function-lifecycle-generic.md) |
| A3 | queues, semaphores, mutexes | `queue.c`, `semphr.h` cross-links | [14](14-queue-as-semaphore-and-mutex.md) (review it first) |
| A4 | notifications, stream and message buffers | `stream_buffer.c`, notification part of `tasks.c` | - |
| A5 | timers, event groups | `timers.c`, `timers.h`, `event_groups.c` | - |
| A6 | memory and safety | `heap_1.c` to `heap_5.c` | [08](08-freertos-eco-connect-apis.md) |
| A7 | Cortex-M4 port | `portable/GCC/ARM_CM4F/port.c`, `portmacro.h` | eco-connect `FreeRTOSConfig.h` |

Examples run on the FreeRTOS POSIX port on the laptop. **Not yet checked:** whether that port runs natively on macOS or needs Linux (a container or VM). For A7, QEMU (installed, `/opt/homebrew/bin/qemu-system-arm`, version 11.1.0) may run FreeRTOS's official QEMU demo for an emulated Arm board; **not yet tried**.

---

## 6. Raw-material format (for the conversion tools)

One Markdown file per topic, `note.md`, with:

1. **YAML frontmatter:** `title`, `series`, `part`, `order`, `kernel_version`, `source_commit`, `status` (`draft` or `verified`), `level`, `tags`.
2. **Body:** claim, concepts, walkthrough with short code excerpts (each labelled with file and function), diagrams, the captured output of the laptop example, pitfalls.
3. **Links:** GitHub permalinks pinned to a commit, so the text still works outside the repo. Never `blob/main/...#L<n>`.
4. **Diagrams:** Mermaid source; SVG or PNG export if the tools need images (**to confirm**).
5. **Verification log** at the end: what was checked against the source, what was run, what is unverified. The tools may drop it from the published version; it stays in the repo.

---

## 7. Doxygen for FreeRTOS and FreeRTOS-Plus (ongoing)

**Starting point** (count of `\defgroup`/`\ingroup` tags in the kernel copy in this repo, V11.1.0): `task.h` 106, `queue.h` 40, `semphr.h` 30, `timers.h` 0; Doxygen tags in `tasks.c` 0, `list.c` 0, `queue.c` 2. The public headers are partly documented; **the internals are not.**

**Method:**
- The upstream source stays an unmodified, pinned submodule. Upgrading is a submodule bump, with no merge of our comments into new code.
- Our documentation lives in `docs/dox/<file>.dox`, using `\file`, `\fn`, `\struct` to attach text to upstream symbols from outside the source.
- `Doxyfile`: `EXTRACT_STATIC`, call and caller graphs (Graphviz), source browser.
- Published on GitHub Pages from CI (the repo is public, so CI minutes are free).
- Each batch in section 5 adds its `.dox` files; the note explains *why*, the Doxygen page is the *reference*.

**Needs:** `brew install doxygen graphviz` (not installed on this laptop as of 2026-12-23).

---

## 8. Repositories

| Repo | Visibility | Holds | State |
|---|---|---|---|
| `eco-connect-gateway` (this one) | public, all rights reserved | the lwIP-based gateway product; teaching notes; content sources | branch `feat/mbedtls-signed-ota` has signed OTA, the supervisor fix, this log; `main` not yet updated |
| `freertos-ecosystem` (name to confirm) | public | FreeRTOS LTS libraries as pinned submodules, laptop examples, notes, `.dox` files, Doxyfile | Vamsi has the upstream code on the laptop; GitHub repo not yet created; local path to share |

---

## 9. This repo: what is done and what is next

**Done (as of 2026-12-24):** firmware with FreeRTOS, lwIP, FatFs, coreMQTT, HTTP, OTA, IO layer, supervisor and watchdog; signed OTA (ECDSA P-256, Mbed TLS 4.1.2, +22.4 KB flash, +14.8 KB RAM); supervisor `last > now` fix; 10 host test suites; CI workflow written (`.github/workflows/ci.yml`, host tests + 8 ARM variants) but **not yet pushed**: GitHub rejects workflow files from a token without the `workflow` scope; README corrected for facts.

**On-board testing (Vamsi, next):**

| Test | What proves it works |
|---|---|
| Boot and console | `Eco-Connect boot`, `SYSCLK=100000000`, FreeRTOS version line |
| ENC28J60 and lwIP | `rev B7`, `netif up`, ping replies |
| HTTP | `curl http://<ip>/temp`, `POST /interval` |
| Serial protocol | `$GET S 04 temp*52` answered on USART1 |
| Watchdog | stall a task (or hold B1 3 s): `task <name> missed`, then a reset |
| MQTT demo | messages on `eco/<node>/temp` at a local broker |
| OTA, CRC only | a good image reaches READY; a corrupted one fails with the CRC reason |
| OTA, signed | own key (`tools/ota_sign.py keygen`): genuine image accepted, tampered and unsigned images rejected; check the OTA task's stack and the 12 KB crypto pool on the target |
| W25Q and FatFs | after the W25Q data path (mentee task) is written: `mounted`, log lines survive a reset |

Capture console logs (and a short video for signed OTA): they are the evidence the README and the articles still lack.

---

## 10. Next actions

| # | Action | Who |
|---|---|---|
| N1 | Give the GitHub token the `workflow` scope (or add the file in the GitHub web editor); then Claude pushes `ci.yml`, checks the first run and fixes Linux-gcc warnings if any | Vamsi, then Claude |
| N2 | Create the empty `freertos-ecosystem` repo on GitHub; share the local path of the downloaded code | Vamsi |
| N3 | Install Doxygen and Graphviz; write the `Doxyfile` and batch A1 | Claude, after N2 |
| N4 | Confirm the input format of the conversion tools (section 6, items 1 and 4) | Vamsi |
| N5 | Flash and test on the board (section 9) | Vamsi |
| N6 | Merge `feat/mbedtls-signed-ota` into `main` when ready | Vamsi decides |
| N7 | Decide the YouTube/Udemy split per library (section 3) | Vamsi |
| N8 | Confirm the copyright name in `LICENSE` ("Vamsi Balemarthy") | Vamsi |
