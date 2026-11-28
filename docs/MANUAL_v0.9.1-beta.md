# LoRaAutonomy v0.9.1-beta — Technical Reference Manual

**Project:** LoRaAutonomy Autonomous Off-Grid Telemetry & Dynamic Mesh Stack  
**Firmware Version:** `0.9.1-beta`  
**Target Hardware:** `LoRaAutonomy_v1.0.0` (ESP32 / SX127x / ATGM336H / BQ27441-G1 / DS3231 / DS18B20)  
**Author / Copyright:** Copyright 2026 `vsvs11`  
**License:** Apache License 2.0  

---

## 1. Release Highlights (`v0.9.0-beta` -> `v0.9.1-beta`)

1. **Power-Rail Stability & Brownout Elimination (`ECO` Arbiter):**
   - `hard_early_clamp_rails()` forces the GNSS power MOSFET (`GPIO 33`) OFF on the very first instruction of `app_main()`.
   - Subsystem startup is staggered by `BOOT_STAGGER_MS = 350 ms` so I2C sensors, BQ27441, and SX127x do not draw simultaneous inrush current.
   - `ECO` acts as a strict mutual-exclusion power-rail governor: on `LoRaAutonomy_v1.0.0` (`ECO_GNSS_RF_COEXIST_ALLOW = 0`), granting a GNSS acquisition lease cleanly suspends LoRa RF (`SX127x SLEEP`), waits `120 ms` for the 3.3V LDO to settle, powers ON ATGM336H until DS3231 UTC calibration completes (or `120 s` lease timeout), cuts `IO33`, and resumes RF.
   - Default SX127x transmit power is reduced from `+17 dBm` to a bench-safe `+10 dBm` (`SX_TX_POWER_DBM = 10`), tunable live via UART CLI (`2..17 dBm`).
   - Cooperative shutdown added to `atgm_close()` so repeated GNSS power cycles never deadlock `__data_mutex`.
2. **Zero-Config Dynamic Mesh TDMA (`D-TDMA`, Beta):**
   - Flash one identical binary onto up to 12+ boards (`TDMA_MAX_SLOTS = 12`, bitmap expandable to 16).
   - Automatic unique `NodeID` (`1..254`) derived from factory ESP32 eFuse MAC address (FNV-1a hash).
   - Autonomous cluster discovery (`LISTEN -> SYNCED / MASTER`), dynamic free-slot claiming via 16-bit `slot_bitmap`, **automatic merging of independently booted clusters**, slot collision hopping, deterministic master failover election, and TTL-limited multi-hop packet relaying with deduplication.
3. **Diagnostics & Interactive UART CLI (`diag.c` + `cli.c`):**
   - Reset reason tracking (`POWERON`, `BROWNOUT`, `PANIC`, `WDT`), stack high-water marks, live RF/Mesh/I2C counters, 24-entry event ring buffer, live I2C scanner, and 15 interactive UART commands over `UART_NUM_0`.

---

## 2. System Architecture & Task Matrix

| Subsystem | Enum ID | Task Name | Priority | Stack | Responsibility |
| :--- | :--- | :--- | :---: | :---: | :--- |
| **CORE** | `SUBSYS_CORE` | `watchdog` | 12 | 3072 B | `EventGroup` heartbeat monitor, age tracking, TPL5010 strobe |
| **TDMA** | `SUBSYS_TDMA` | `tdma` | 10 | 4096 B | SX127x SPI/DIO0 ISR loop, D-TDMA timing & RF suspend control |
| **ECO** | `SUBSYS_ECO` | `eco` | 9 | 4096 B | BQ27441 polling, hysteresis battery policy, GNSS/RF rail arbiter |
| **HARD** | `SUBSYS_HARD` | `hard` / `atgm_rx` | 8 / 6 | 4096 / 4096 B | Shared I2C0, DS3231 UTC sync, ATGM336H NMEA/1PPS, DS18B20 |
| **CORE** | `SUBSYS_CORE` | `core_hb` | 5 | 2048 B | Core uptime monitor & heartbeat reporter |
| **CORE** | `SUBSYS_CORE` | `cli` | 4 | 4096 B | Non-blocking interactive UART0 command terminal |

---

## 3. Smart ECO Power-Rail Arbiter (`src/subsystems/eco/eco.c`)

To protect the 3.3V LDO on 2-layer `LoRaAutonomy_v1.0.0` boards from brownout resets while maximizing field battery life, `SUBSYS_ECO` enforces both a 3-tier battery policy and a rail mutual-exclusion state machine:

| ECO Mode | Entry Threshold | Exit Threshold | Rail State (`eco_rail_state_t`) | Behavior |
| :--- | :--- | :--- | :--- | :--- |
| **NORMAL** | Default / Recovery | — | `RF_ACTIVE` or `GNSS_SYNC` | LoRa D-TDMA active. Periodic (`3600 s`) or CLI-requested (`gps sync`) GNSS lease cleanly suspends RF for up to `120 s`, calibrates DS3231, cuts `IO33`, and resumes RF. |
| **POWER_SAVE** | `SoC <= 25%` or `V <= 3500 mV` | `SoC >= 32%` and `V >= 3600 mV` | `RF_ACTIVE` | GNSS leases blocked (`IO33` OFF). Node runs solely on DS3231 TCXO + LoRa mesh. |
| **CRITICAL** | `SoC <= 10%` or `V <= 3300 mV` | `SoC >= 15%` and `V >= 3420 mV` | `LOW_POWER` | GNSS OFF, RF cleanly suspended (`SX127x SLEEP` via `EVT_RF_CTRL`), BQ27441 enters `HIBERNATE`. Auto-resumes when charged. |

---

## 4. Dynamic Auto-Joining & Auto-Merging Mesh (`D-TDMA`)

### 4.1 Node Lifecycle & Cluster Merging (`src/subsystems/lora_tdma/mesh.c`)

1. **Zero-Config Addressing:** Each node hashes its 6-byte factory eFuse MAC into `node_id` in `1..254` (`0xFF` = broadcast). Optional override via `TDMA_NODE_ID_OVERRIDE` or CLI `node id <1..254>`.
2. **Passive Discovery (`MESH_STATE_LISTEN`):** On boot (or RF resume), the node listens silently for `2` superframes plus node-specific jitter.
   - If any valid packet is heard -> adopts `master_id`, synchronizes slot phase (`(rx_slot + 1) % TDMA_MAX_SLOTS`), claims a free slave slot (`1..11`) from the merged 16-bit `slot_bitmap`, and transitions to `MESH_STATE_SYNCED`.
   - If the channel remains silent -> promotes itself to `MESH_STATE_MASTER`, claims **Slot 0**, and begins transmitting telemetry/beacons.
3. **Automatic Cluster Merge:** If two groups of boards were powered on out of range (each electing its own Master) and later come into radio range, the Master with the **larger `cluster_size`** (tie-breaker: **higher `master_id`**) wins. The lower-ranked Master automatically yields, transitions to `MESH_STATE_SYNCED`, adopts the winning `master_id` and slot phase, and picks a free slot; its former peers follow seamlessly on the next frames.
4. **Collision Resolution & Failover:**
   - **Slot Collision:** If a node hears another direct peer using its own `slot_idx`, the node with the lower `node_id` immediately hops to a new unoccupied slot.
   - **Master Failover:** If `master_id` is silent for `4` consecutive superframes (`TDMA_MASTER_TIMEOUT_SF`), the surviving peer with the lowest slot index promotes itself to `MESH_STATE_MASTER` at Slot 0.
5. **Multi-Hop Controlled Relay:** Frames with `ttl > 1` (default `TDMA_DEFAULT_TTL = 2`) are checked against a 32-entry `(id_sender, num_packet)` deduplication ring buffer. Unseen frames are decremented (`ttl - 1`), stamped with `id_relay = my_node_id`, re-checksummed, and pushed to `lora_tasks` (`LORA_TX_PRIO_RELAY`) for transmission in the node's own TDMA slot.

### 4.2 Wire Packet Format (`src/subsystems/lora_tdma/lora_packet.h`)

Header size: **15 bytes**. Telemetry payload: **16 bytes** (Total = **31 bytes**, ~67 ms Time-on-Air at SF7 / 125 kHz inside a `300 ms` slot).

| Offset | Field | Type | Description |
| :---: | :--- | :--- | :--- |
| `0` | `id_recipient` | `uint8_t` | Destination ID (`0xFF` = broadcast) |
| `1` | `id_sender` | `uint8_t` | Originating node ID (`1..254`) |
| `2` | `id_relay` | `uint8_t` | Last-hop forwarder node ID |
| `3` | `type_paket` | `uint8_t` | `0x01` Beacon, `0x02` Telemetry, `0x03` Text Message |
| `4` | `ttl` | `uint8_t` | Remaining hop count (`1..4`) |
| `5` | `slot_idx` | `uint8_t` | Transmitter TDMA slot (`0..15`) |
| `6` | `master_id` | `uint8_t` | Cluster Master ID |
| `7` | `cluster_size` | `uint8_t` | Known active node count in cluster (used for merge priority) |
| `8..9` | `slot_bitmap` | `uint16_t` | Bitmask of occupied slots (`bit i = slot i occupied`) |
| `10..11` | `flags` | `uint16_t` | `GPS_FIX`, `PPS_LOCK`, `BQ_ONLINE`, `RTC_ONLINE`, `IS_MASTER` |
| `12` | `num_packet` | `uint8_t` | Per-sender monotonic sequence number |
| `13` | `crc` | `uint8_t` | SW CRC-8 (poly `0x07`) across header + payload |
| `14` | `payload_len` | `uint8_t` | Payload byte length |
| `15..` | `payload[]` | `uint8_t[]` | `telemetry_payload_t` (16 B) or UTF-8 text message (up to 80 B) |

---

## 5. Interactive Beta UART CLI Reference (`115200` baud)

Connect with `pio device monitor -b 115200` (or `picocom -b 115200 /dev/ttyUSB0`). Tip: run `log 2` to hide info logs while typing commands.

| Command | Action |
| :--- | :--- |
| `help` | Display command reference |
| `status` | Consolidated dashboard: reset reason, uptime, heap, mesh, ECO, RTC, GPS, temps, counters |
| `tasks` | List all kernel-registered tasks with priority, stack size, free stack HWM, and WDT ages |
| `mesh` | Print D-TDMA state, Node/Master ID, assigned slot, 16-bit slot bitmap, RF/mesh counters |
| `peers` | Tabulated neighbor list (Node ID, Slot, RSSI, SNR, Vbat, SoC, Temp, Sats, Hops, Age) |
| `send <id\|all> <text>` | Transmit a text message over the mesh (relayed up to `TTL` hops) |
| `eco` / `eco mode <auto\|normal\|save\|crit>` | Inspect BQ27441 & power arbiter, or force an ECO mode override live |
| `gps <on\|off\|sync\|status>` | Inspect GNSS status, trigger a safe RF-suspended sync lease, or hold GNSS ON/OFF |
| `rtc` / `rtc set YYYY-MM-DD HH:MM:SS` | Read DS3231 clock/die temperature or manually set UTC time |
| `lora` / `lora power <2..17>` / `lora sf <7..12>` | View SX127x config or change TX power / Spreading Factor live without reboot |
| `node id <1..254>` | Override runtime Node ID and re-enter passive discovery |
| `log <0..4>` | Adjust ESP-IDF log verbosity (`0=none`, `1=err`, `2=warn`, `3=info`, `4=debug`) |
| `events` | Dump the 24-entry diagnostic event ring buffer with millisecond timestamps |
| `i2c scan` | Live thread-safe scan of I2C0 (`0x03..0x77`) identifying BQ27441 (`0x55`) and DS3231 (`0x68`) |
| `reboot` | Perform clean software restart |

---

## 6. Quick Multi-Node Bench Test (2 to 10+ Boards)

1. Build and flash the **exact same binary** onto every board:
   ```bash
   pio run -t clean && pio run -t upload
   ```
2. Power on boards in any order (or power on two separate groups first, then bring them together).
3. Connect UART monitor (`115200` baud), run `log 2`, then run `status` and `peers` to watch boards elect a Master, assign non-overlapping slots in `slot_bitmap`, and merge automatically.
4. Send a test broadcast from any board:
   ```text
   lora> send all ping from bench node
   ```
