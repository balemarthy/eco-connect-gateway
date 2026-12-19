# Research: Can the IEEE 802.15 Family Be Added to This Repo?

| | |
|---|---|
| Date | 2026-12-19 |
| Question | Which IEEE 802.15 (wireless personal area network) standards could realistically be added to the Eco-Connect Gateway (STM32F411RE, ENC28J60 Ethernet, shared SPI2, FreeRTOS, lwIP 2.2.0), for teaching and as freelance portfolio evidence? |
| Method | targeted web searches (excerpts only, not full-page reads) plus reading this repo's vendored lwIP |
| Confidence | **medium.** Facts marked "verified" were seen in a source. Everything else is labelled. No hardware was involved and nothing was built. |

---

## 1. The Landscape

What was verified:

| Item | Finding | Source |
|---|---|---|
| 802.15 working group | Runs several task groups at the time of writing: **TG4ab** next-generation UWB, **TG4ac** privacy, **TG4ad** next-generation SUN PHYs, **TG4ae** ASCON, **TG6ma** body area networks (revision of 15.6-2012), **TG7a** optical camera communication, **TG9a** EDHOC, **TG14** UWB ad-hoc, **TG15** narrow-band ad-hoc, **TG16t** licensed narrowband | [ieee802.org/15](https://www.ieee802.org/15/) |
| 802.15.4 | Defines the physical and MAC layers of low-rate wireless personal area networks | Wikipedia excerpt |
| 802.15.4 as a base | "provides the wireless foundation for **Zigbee and Thread**, including **Matter-over-Thread** products" | [Silicon Labs blog](https://www.silabs.com/blog/build-more-reliable-802-15-4-wireless-networks) |
| 802.15.1 | Described as "more commonly known as Bluetooth" | textbook excerpt; current IEEE status **not checked** |
| 802.15.6 | IEEE's site lists an **IEEE 802.15.6-2026** entry, "IEEE Standard for Wireless Body Area Networks"; publication status **not checked** | [standards.ieee.org](https://standards.ieee.org/ieee/802.15.6/10941/) |
| UWB | UWB work in the group is tied to the CCC (car key) and FiRa consortiums | industry excerpt |

Mapping onto this repo's domains (technology fit, not product advice):

| 802.15 piece | What it is used for | Repo domain it serves |
|---|---|---|
| **802.15.4** (2.4 GHz, plus sub-GHz variants) | Zigbee, Thread, Matter-over-Thread, 6LoWPAN, industrial mesh | IoT, building automation, industrial |
| **802.15.4g** (SUN, "smart utility") | Utility and metering networks; the "NG-SUN" task group suggests it is still evolving | smart energy / metering |
| **802.15.4z / UWB** | Secure ranging, digital car key | automotive |
| **802.15.6** (body area networks) | Wearable and medical sensor networks | medical devices |
| **802.15.1** | Bluetooth, now specified by the Bluetooth SIG | IoT, consumer, medical |

The 802.15.4g and 802.15.4z rows come from background knowledge and the task-group names above; they were not confirmed against the standards themselves.

---

## 2. What lwIP Gives Us (verified in this repo and online)

| Fact | Evidence |
|---|---|
| lwIP 2.2.0 ships a **6LoWPAN network interface** for IPv6 over IEEE 802.15.4: it fragments IPv6 into 802.15.4 frames and compresses headers. Its source states it aims to conform to **IEEE 802.15.4-2015, RFC 4944 and RFC 6282** | lwIP docs, `lowpan6.c` description |
| It is **IPv6 only**: the IPv4 output function (`lowpan4_output`) just returns an error | `lowpan6.c` in a public lwIP fork |
| lwIP also ships **ZEPIF**, a netif that **tunnels 6LoWPAN over UDP using the ZigBee Encapsulation Protocol (ZEP)**, so 802.15.4 traffic can be exercised and captured **without any radio**. It is built only when `LWIP_IPV6 && LWIP_UDP`. With IPv4 enabled it defaults to broadcasting ZEP frames | `zepif.h` and `zepif.c` |
| This repo vendors the **headers** `netif/lowpan6.h`, `lowpan6_ble.h`, `lowpan6_common.h`, `lowpan6_opts.h`, `ieee802154.h`, `zepif.h`, but **not the sources** (`src/netif/` holds only `ethernet.c`) | `ls third_party/lwip/src/netif` |
| This build has **`LWIP_IPV6 0`** | [lwipopts.h](../../middleware/lwip_port/lwipopts.h) |
| lwIP's own source cites RFC 7668 (IPv6 over Bluetooth LE) 17 times and RFC 4861/4862 (IPv6 neighbour discovery) often; those are the IPv6 and 6LoWPAN RFCs that [docs/content/rfc-map.md](../content/rfc-map.md) put in "skip for now" because IPv6 is off | grep of the lwIP tree |

Consequence: enabling any 6LoWPAN path means **turning on IPv6 in lwIP**, which costs flash and RAM that has not been measured here. The repo currently has about 40 KB of free RAM in the default build ([memory-budget.md](../memory-budget.md)).

---

## 3. Options, Ranked by Fit

### Option A: ZEP lab, no radio (software only)

Run lwIP's 6LoWPAN netif over ZEP on top of the existing Ethernet link. A PC runs Wireshark, which can decode 802.15.4 and ZEP frames, so every 6LoWPAN fragment and compressed header can be inspected.

- **Needs:** IPv6 on, plus `lowpan6.c` and `zepif.c` vendored unmodified, dual-stack IPv4 and IPv6, and a second netif.
- **Unknown:** the RAM and flash cost on the F411. Measure on a host build first.
- **Teaching value:** high (RFC 4944 fragmentation and RFC 6282 compression made visible, no hardware purchase).
- **Portfolio value:** medium. It is a real implementation, but it is a simulation of the radio.

### Option B: Network co-processor (NCP) over UART or SPI

Add an 802.15.4 module that runs the Thread (or Zigbee) stack itself. The F411 becomes the **application MCU** and speaks the **Spinel** protocol to the module. OpenThread documents two designs: **RCP** (radio co-processor: the OpenThread core runs on the host, the module is only a MAC and radio) and **NCP** (the whole Thread stack runs on the module). Spinel works with both, over UART or SPI.

- **RCP is a poor fit for an F411:** it moves the full OpenThread core onto the host. (Size not measured here; it is a large C++ codebase.)
- **NCP is a good fit:** the F411 needs only a Spinel client plus the existing JSON, registry and storage code.
- **Needs:** a module with an NCP firmware image (for example an nRF52840 board: Nordic's dongle sample is documented as an RCP build, so check which firmware is available), and a UART or SPI link.
- **Teaching value:** high. The "application MCU plus network co-processor" split is how many commercial products are built.
- **Portfolio value:** high for IoT and building-automation clients.

### Option C: Native 802.15.4 transceiver on the shared SPI2 bus

Add an SPI transceiver and write a MAC driver: frame TX/RX, acknowledgements, CSMA, address filtering, then a lwIP netif on top of it.

- **Parts mentioned in the results:** MRF24J40 (Microchip), AT86RF233 (used in Linux wpan setups over SPI), CC2520 (its datasheet excerpt shows an **NRND**, "not recommended for new designs", marking).
- **Availability and lifecycle were not confirmed** for any of them. Check distributors before buying.
- **Needs:** IPv6 for 6LoWPAN as in option A, plus a driver. The driver fits your existing "mentee task with a contract" pattern, as the W25Q data path does.
- **Cost:** high. It is the most work and the most hardware risk, and it competes for SPI2 with the ENC28J60 and the W25Q.
- **Teaching value:** very high for MAC and driver work. **Portfolio value:** high if finished, but the finishing cost is large.

### Option D: Bluetooth (802.15.1 lineage) over HCI

Bluetooth Low Energy through a controller module reached over UART HCI. Technically specified by the Bluetooth SIG, so it is a neighbour of this family rather than part of the IEEE work. Not researched in detail here.

### Option E: UWB (802.15.4z), body area networks (802.15.6), others

Interesting for **automotive** (UWB car key and ranging) and **medical** (body area networks). No hardware path was researched. Treat these as **content-only** (explainer articles) until there is a client reason to build.

### Summary

| Option | Hardware | RAM/flash unknown | Effort | Teaching | Portfolio |
|---|---|---|---|---|---|
| A. ZEP lab | none | yes (IPv6) | medium | high | medium |
| B. NCP module | 1 module + wiring | small (Spinel client) | medium | high | high |
| C. SPI transceiver + MAC | 1 transceiver | yes (IPv6 + driver) | **high** | very high | high, if finished |
| D. BLE over HCI | 1 module | not researched | medium | medium | medium |
| E. UWB, BAN | n/a | n/a | n/a | articles only | articles only |

---

## 4. Recommendation

1. **Treat 802.15 as a stretch track, after the higher-return items** in [project-plan.md](../project-plan.md): signed OTA, SNTP, TFTP, CI, tests and evidence. Wireless breadth is a differentiator only once the fundamentals are demonstrably solid.
2. **Start with content, then option A, then option B.**
   - Content first: extend the RFC map with RFC 4944 and RFC 6282 against lwIP's `lowpan6.c`. This costs only reading and is where the interesting deviations will be.
   - Option A on a **host build** first (no board), to measure what IPv6 plus 6LoWPAN costs before touching the F411's RAM.
   - Option B when a client conversation or a track needs real radio.
3. **Avoid option C unless you want the driver itself as the showpiece.** It is the most expensive path and the part lifecycle risk is unresolved.
4. **Name it correctly in pitches.** Say "IEEE 802.15.4 and 6LoWPAN via lwIP" or "Thread via a network co-processor", not "802.15 support". The group is large, and most of it is not something this board will implement.

---

## 5. Open Questions

- What do IPv6, ND, and 6LoWPAN add to flash and RAM in this build? (Measure on a host build, then on the target.)
- Which NCP firmware is actually available for an inexpensive module you can buy? (Verify against the vendor's current documentation before purchasing.)
- Are the SPI transceivers above still in production? (Distributor check.)
- What is the current IEEE status of 802.15.1 and 802.15.6-2026? (Not checked.)

## 6. Sources Consulted

Web search excerpts (not full pages), 2026-12-19:
[ieee802.org/15](https://www.ieee802.org/15/), [IEEE 802.15.6 entry](https://standards.ieee.org/ieee/802.15.6/10941/), [lwIP 6LoWPAN docs](https://www.nongnu.org/lwip/2_1_x/group__sixlowpan.html), [lwIP zepif.h](https://www.nongnu.org/lwip/2_1_x/zepif_8h.html), [OpenThread co-processor designs](https://openthread.io/platforms/co-processor), [Silicon Labs OpenThread multiprotocol architecture](https://docs.silabs.com/openthread/latest/multiprotocol-solution-linux/system-architecture), [Silicon Labs 802.15.4 article](https://www.silabs.com/blog/build-more-reliable-802-15-4-wireless-networks), [MRF24J40 data sheet](https://ww1.microchip.com/downloads/en/devicedoc/39776c.pdf). Local: `third_party/lwip/src/include/netif/`, `middleware/lwip_port/lwipopts.h`, `docs/memory-budget.md`.
