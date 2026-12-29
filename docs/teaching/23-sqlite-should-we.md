# 23 — Should Eco-Connect Use SQLite? (decision note)

| | |
|---|---|
| Owner | Vamsi |
| Logged | 2026-12-26 |
| Question | Would adding SQLite complicate the project, or make it a powerful part of it? |
| Short answer | **Not on the F411: it does not fit. Possible later on the F767 as an optional module and a book chapter. LittleFS comes first.** |
| Status | recommendation; Vamsi decides |
| Correction, 2026-12-28 | Measured, not estimated: SQLite **does fit on the F411 without networking**. `make NET=0 FATFS=0 SQLITE=1` links at 395 KB flash (77%) and 101.5 KB RAM (79%), with a RAM-only database of the last 256 readings. With networking it does not link (RAM short by 16.6 KB). Persistence on the W25Q still needs a file VFS, and the wear problem in section 4 still stands. Code: branch `feat/net-profile`, commit `cadbcca`. |

---

## 1. What SQLite would bring

SQLite is a complete SQL database engine in one C library, storing a whole database in one file. On this gateway it would give:

- **Queries instead of scans:** "average temperature per hour for the last day", "all readings above 30 °C", answered by `SELECT ... WHERE ... GROUP BY`.
- **Indexes:** fast lookups by time, even with many records.
- **Transactions:** a group of writes either all happens or none does, even across a power cut (with its journal).
- **A schema:** columns with types, instead of JSON lines that every reader must parse.
- **A skill companies ask for:** "SQLite on a microcontroller" is a strong portfolio line and a good chapter.

## 2. What it costs here

| Cost | Figure | Source |
|---|---|---|
| Code size | about **590 KB** compiled with `-Os` (gcc, 64-bit ARM) | sqlite.org/footprint, read 2026-12-26 |
| Code size, all features | "less than **900 KiB**" | sqlite.org/about, read 2026-12-26 |
| Code size, **measured for this chip** | SQLite 3.55.0 amalgamation, `arm-none-eabi-gcc` 13.3.1 `-Os -mcpu=cortex-m4 -mthumb`, `SQLITE_OS_OTHER`, no threads, `MEMSYS5`: **424 KB** code + 6 KB data. With 32 `SQLITE_OMIT_*` options that work on the amalgamation (plus `SQLITE_DQS=0`, `SQLITE_UNTESTABLE`): **348 KB** + 4 KB | compiled 2026-12-27 (object file only, not linked; libc/libgcc and a VFS come on top) |
| Omit options that need the canonical sources | `OMIT_WINDOWFUNC`, `OMIT_CTE`, `OMIT_TRIGGER`, `OMIT_VIEW` and the other grammar options break the amalgamation build (`'Select' has no member named 'pWinDefn'`) | compiled 2026-12-27 |
| The whole firmware today, for comparison | `DEMO=none`: about 100 KB flash, of which lwIP about 37 KB code + up to 9 KB strings, 31 KB RAM | map file, 2026-12-27 |
| The same firmware without networking | `make NET=0`: 44.7 KB flash, 52.4 KB RAM (was 99.7 KB, 90.2 KB) | linker, 2026-12-27 |
| Without networking and file system | `make NET=0 FATFS=0`: 36.7 KB flash, 44.1 KB RAM; `FATFS=0` alone: 91.8 KB, 81.9 KB | linker, 2026-12-28 |
| **Linked into the firmware** | `make NET=0 FATFS=0 SQLITE=1`: **395,128 B flash, 101,552 B RAM**; `NET=0 SQLITE=1`: 403,112 B, 109,872 B; with networking: RAM overflows by 16,616 B. SQLite adds ~350 KB flash and ~57 KB RAM (48 KB heap, +3 KB storage stack, ~5 KB statics) | linker, 2026-12-28 |
| SQLite heap and stack on a Cortex-M4 | the readings workload (1000 inserts, 256 rows kept, 512-byte pages, memsys5) runs in **37 KB** of heap at least (peak 35.8 KB) and uses **4,280 B** of stack; on the 64-bit host it needs 42 KB | QEMU `mps2-an386`, `tools/qemu_m4/run.sh`, 2026-12-28 |
| F411 flash, total | 512 KB, already holding this firmware | [STM32F411RETX_FLASH.ld:17](../../bsp/STM32F411RETX_FLASH.ld#L17) |
| F411 RAM in use | about 90 KB of 128 KB is `.bss` before SQLite would need a page cache (a 2026-12-19 build, note 18 section 3.4) | note 18 |
| F767 flash / RAM | 2 MB / 512 KB | note 22 |

The footprint figures are for a 64-bit target. A 32-bit Thumb-2 build with features left out will be smaller, but nobody has measured it for this project yet. Even so, **it cannot fit in the F411's 512 KB next to the firmware.** On the F767 it fits, with room to spare, unless OTA later needs two firmware images in the internal flash.

## 3. The porting work (on the F767)

| Piece | What it means |
|---|---|
| OS layer | build with `SQLITE_OS_OTHER=1` and register our own VFS (virtual file system): open, read, write, sync, file size, lock, delete, on top of FatFs |
| Memory | no `malloc`: `SQLITE_ENABLE_MEMSYS5` with one fixed buffer handed over by `sqlite3_config(SQLITE_CONFIG_HEAP, ...)`, matching this repo's no-heap rule |
| Threads | one database task owning the connection, the same pattern as the storage task ([13-storage-task.md](13-storage-task.md)); build single-threaded |
| Temp files | `SQLITE_TEMP_STORE=3` (memory) so it never needs a temp directory |
| Registry | a new key, for example `query`, so HTTP and serial can run fixed, named queries (never raw SQL from the network) |

## 4. The real problem: flash wear

- SQLite writes in pages, and its rollback journal writes each changed page **twice** (journal, then database).
- The W25Q is NOR flash: every rewrite means erasing a 4 KB sector first, and each sector survives a limited number of erases.
- FatFs has **no wear leveling**. The project plan already flags that today's JSON-line log wears out the directory sector in about 37 days at the default rate (open item 3 in [project-plan.md](../project-plan.md), endurance figure unverified).
- SQLite on FatFs on NOR flash would make this **worse**, not better.

## 5. Recommendation

1. **Now (F411):** no SQLite. Keep the RAM tail plus JSON lines. Fix the wear problem first.
2. **Next storage step:** **LittleFS** instead of FatFs on the W25Q. It is designed for NOR flash, levels wear, and survives power loss. It is a smaller change and fixes a real defect.
3. **Later (F767):** SQLite as an optional build module (`STORAGE=sqlite`) and a book chapter, **if** a feature needs a query that a scan of a ring buffer cannot answer in time.
4. **The rule to teach:** add a database when your questions about the data outgrow a loop over an array, not before.

## 6. For the book

This decision itself is a good short chapter: "the feature everyone asks for, and why we waited". Measure the Thumb-2 footprint on the F767 when the time comes. That number does not exist yet, and it would be original material.
