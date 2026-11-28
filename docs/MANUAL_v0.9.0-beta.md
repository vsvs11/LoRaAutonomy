# LoRaAutonomy v0.9.0-beta — Technical Reference Manual

**Project:** LoRaAutonomy Autonomous Off-Grid Telemetry & Mesh Stack  
**Firmware Version:** `0.9.0-beta`  
**Target Hardware:** `LoRaAutonomy_v1.0.0` (ESP32 / Semtech SX127x / ATGM336H / BQ27441-G1 / DS3231 / DS18B20)  
**Author / Copyright:** Copyright 2026 `vsvs11`  
**License:** Apache License 2.0  

---

## 1. System Architecture

LoRaAutonomy `v0.9.0-beta` is implemented in pure C on top of FreeRTOS and ESP-IDF. Rather than running peripheral polling and RF state machines inside a single monolithic super-loop, the firmware partitions responsibilities across four isolated subsystems (`SUBSYS_CORE`, `SUBSYS_TDMA`, `SUBSYS_ECO`, `SUBSYS_HARD`) managed by a lightweight kernel task registry (`src/kernel.c`).

### 1.1 Subsystem Overview

| Subsystem | Enum ID | FreeRTOS Task(s) | Priority | Stack | Primary Responsibilities |
| :--- | :--- | :--- | :---: | :---: | :--- |
| **CORE** | `SUBSYS_CORE` | `watchdog`, `core_hb` | 12 / 5 | 3072 / 2048 B | Task registry, `EventGroup` heartbeat supervision, external TPL5010 watchdog strobing |
| **TDMA** | `SUBSYS_TDMA` | `tdma` | 10 | 4096 B | Semtech SX127x 433 MHz control, DIO0 ISR handling, TDMA slot timing, CRC-8 telemetry framing |
| **ECO** | `SUBSYS_ECO` | `eco` | 9 | 4096 B | TI BQ27441-G1 fuel gauge polling, hysteresis power state machine, load shedding |
| **HARD** | `SUBSYS_HARD` | `hard`, `atgm_rx` | 8 / 6 | 4096 / 4096 B | Shared I2C0 arbitration, DS3231 RTC calibration, ATGM336H GNSS + 1PPS capture, DS18B20 sampling |

### 1.2 Inter-Subsystem Data Flow

All cross-subsystem data exchanges use thread-safe copy-out getters backed by dedicated FreeRTOS mutexes (`s_hard_mutex`, `s_eco_mutex`, `s_kernel_mutex`, `s_i2c_mutex`), eliminating shared mutable global state:

1. `HARD` polls DS3231, ATGM336H, and DS18B20, updates `hard_telemetry_t`, and automatically synchronizes DS3231 UTC time whenever a valid GNSS fix is acquired.
2. `ECO` polls BQ27441-G1 over the mutex-protected `i2c_bus`, evaluates battery State-of-Charge (SoC) and terminal voltage against hysteresis thresholds, and commands `HARD` (`hard_set_gps_power`) or `KERNEL` (`kill_subsystem(SUBSYS_TDMA)`) during low-battery transitions.
3. `TDMA` queries `eco_get_telemetry()` and `hard_get_telemetry()` at the start of its assigned transmit slot, packs a 24-byte binary frame, and transmits asynchronously via SX127x.
4. `CORE` (`watchdog`) blocks on `xEventGroupWaitBits()` for all active subsystem heartbeat bits (`WDT_BIT_CORE | WDT_BIT_TDMA | WDT_BIT_ECO | WDT_BIT_HARD`). When a subsystem is intentionally shed (e.g. `TDMA` in `ECO_MODE_CRITICAL`), `watchdog_unregister()` removes its bit from the expected mask so supervision continues uninterrupted.

---

## 2. Hardware Pinout & Bus Allocation (`LoRaAutonomy_v1.0.0`)

All board-level GPIO assignments and bus frequencies are centralized in `include/config.h` under the `LORAAUTONOMY_V1_0` build flag.

| Peripheral | Bus / Interface | Signal | ESP32 GPIO | Notes |
| :--- | :--- | :--- | :---: | :--- |
| **SX1276 / SX1278** | `SPI3_HOST` (VSPI, 4 MHz) | MOSI / MISO / SCLK | `23` / `19` / `18` | LoRa 433 MHz transceiver |
| **SX1276 / SX1278** | Control / IRQ | CS / RST / DIO0 | `5` / `14` / `2` | DIO0 configured for `RxDone` / `TxDone` rising edge |
| **BQ27441-G1** | `I2C_NUM_0` (100 kHz) | SDA / SCL | `21` / `22` | 7-bit I2C address `0x55`, internal pull-ups enabled |
| **DS3231 RTC** | `I2C_NUM_0` (100 kHz) | SDA / SCL | `21` / `22` | 7-bit I2C address `0x68`, shares `i2c_bus` mutex |
| **ATGM336H GNSS** | `UART_NUM_1` (9600 bps) | TX / RX | `26` / `27` | NMEA 0183 (`GGA`, `RMC`, `GSA`, `GSV`, `ZDA`, `TXT`) |
| **ATGM336H GNSS** | Timing / Power Gate | 1PPS / MOSFET Gate | `13` / `33` | `GPIO 13` captures 1PPS rising edge; `GPIO 33` gates VCC |
| **DS18B20** | 1-Wire (Open-Drain) | DQ | `4` | Hardware CRC-8 validated scratchpad reads |
| **ILI9341 (Bench)** | `SPI2_HOST` (HSPI, 26 MHz) | MOSI / SCLK / CS / DC / RST | `32` / `25` / `15` / `16` / `17` | Optional bench debug display; avoids flash pins `6..11` |
| **TPL5010 (Optional)** | Digital Output | DONE | `-1` (disabled) | Configure `WDT_TPL_DONE_NUM` if populated on PCB |

---

## 3. Microkernel & Watchdog Supervisor (`SUBSYS_CORE`)

### 3.1 Kernel API (`src/kernel.h`)

All tasks are registered in a static table (`TASKS_MAX = 15`) tagged with `subsys_id_t`:

- `kernel_err_t kernel_init(void)` — initializes the kernel registry mutex.
- `kernel_err_t create_task(name, func, arg, stack_bytes, priority, out_handle, subsys_id)` — validates stack bounds (`1024..16384` bytes), creates the FreeRTOS task, and records its handle and subsystem ID.
- `kernel_err_t kill_task(TaskHandle_t handle)` — removes a single task from the registry and calls `vTaskDelete()`.
- `kernel_err_t kill_subsystem(subsys_id_t subsys_id)` — atomically collects all tasks belonging to `subsys_id`, clears their registry slots, and terminates them cleanly (deferring self-deletion if called from within the target subsystem).
- `kernel_err_t create_queue(queue_len, item_size, out_queue)` — allocates a FreeRTOS queue with standardized `kernel_err_t` error codes.

### 3.2 Watchdog Supervisor (`src/subsystems/core/watchdog.c`)

Each active subsystem calls `watchdog_register(WDT_BIT_*)` during startup and invokes `watchdog_report(WDT_BIT_*)` on every main loop iteration. The supervisor task waits up to `HEARTBEAT_TIMEOUT_MS` (5000 ms) for all registered bits to assert simultaneously. If all subsystems report within the window, `tpl5010_feed()` emits a 50 us pulse; otherwise, the missing bitmask is logged for fault isolation.

---

## 4. Hardware & Time Synchronization Subsystem (`SUBSYS_HARD`)

### 4.1 Shared I2C Bus Arbitration (`src/drivers/i2c_bus.c`)

Because both the BQ27441-G1 fuel gauge and DS3231 RTC reside on `I2C_NUM_0` (`GPIO 21/22`), `i2c_bus_write()` and `i2c_bus_read()` serialize all transactions through `s_i2c_mutex` with a 100 ms timeout. Neither device driver tears down the shared I2C driver on close.

### 4.2 GNSS 1PPS Capture & Clock Discipline (`src/drivers/atgm336h.c`)

- **IRAM & FPU-Safe ISR:** `atgm_pps_isr()` executes in IRAM using strictly integer arithmetic (`__drift_ppm_x100` fixed-point IIR filter) and `xTimerResetFromISR()`, preventing Xtensa FPU coprocessor exceptions inside interrupt context.
- **Drift-Compensated Unix Time:** `atgm_get_synced_unix_us()` combines the integer UTC epoch decoded from `$GNRMC`/`$GNZDA` with microsecond elapsed time since the latest 1PPS rising edge, corrected by the measured local crystal drift in PPM.
- **RTC Calibration:** Whenever `gps_fix_valid` is true, `hard_task()` writes UTC calendar fields into the DS3231 (`ds3231_set_time()`) on first lock and every `HARD_RTC_RESYNC_SEC` (3600 s), clearing the Oscillator Stop Flag (`OSF`).

---

## 5. Adaptive Power Management (`SUBSYS_ECO`)

`eco_task()` initializes the TI BQ27441-G1 fuel gauge with a 1S Li-Ion battery profile (`2000 mAh`, `7400 mWh`, `3200 mV` terminate voltage, `100 mA` taper current) and samples voltage, average current, power, SoC, capacity, internal/pack temperature, and State-of-Health (SoH) every 2000 ms. If the fuel gauge IC is absent on a bench board, the subsystem logs a warning and remains in `ECO_MODE_NORMAL` without blocking boot.

### 5.1 Hysteresis State Machine

| State | Enum | Entry Condition | Exit Condition | Hardware & Subsystem Action |
| :--- | :--- | :--- | :--- | :--- |
| **Normal** | `ECO_MODE_NORMAL` | Default / recovery | — | Full operation: SX127x TDMA active, ATGM336H powered ON, BQ27441 active |
| **Power Save** | `ECO_MODE_POWER_SAVE` | `SoC <= 25%` or `V <= 3500 mV` | `SoC >= 32%` and `V >= 3600 mV` | Cuts ATGM336H MOSFET (`IO33` OFF); maintains UTC via DS3231 TCXO; keeps LoRa TDMA alive |
| **Critical** | `ECO_MODE_CRITICAL` | `SoC <= 10%` or `V <= 3300 mV` | `SoC >= 15%` and `V >= 3420 mV` | Cuts GNSS power, unregisters `WDT_BIT_TDMA`, calls `kill_subsystem(SUBSYS_TDMA)`, puts SX127x in `SLEEP` and BQ27441 in `HIBERNATE` |

---

## 6. LoRa TDMA Protocol & Telemetry Framing (`SUBSYS_TDMA`)

### 6.1 Radio Configuration (`src/drivers/sx127x.c`)

- **Carrier Frequency:** 433 MHz (`FRF = 0x6C4000`)
- **Modulation:** LoRa, Bandwidth = 125 kHz (`bw_idx = 7`), Spreading Factor = SF7, Coding Rate = 4/5 (`cr_idx = 5`), Sync Word = `0x12`, Hardware Payload CRC enabled.
- **Mode Transition Safety:** `lora_init()` enforces the Semtech datasheet sequence (`MODE_SLEEP` in FSK -> `MODE_LONG_RANGE_MODE | MODE_SLEEP` -> `MODE_STDBY`) and verifies `REG_VERSION == 0x12`.

### 6.2 Slotted Channel Access (`src/subsystems/lora_tdma/tdma.c`)

Time is divided into fixed slots of `TDMA_SLOT_US = 500,000 us` (500 ms) across `TDMA_NUM_NODES = 3` nodes. Each node transmits only when `(s_current_slot % TDMA_NUM_NODES) == TDMA_NODE_ID`, keeping the transceiver in `RX_CONTINUOUS` during all other slots. When a slave node (`TDMA_NODE_ID != 0`) receives a valid frame from Master `Node 0`, it resets its slot phase to slot `1` and restarts its periodic `esp_timer` to eliminate clock drift across the mesh.

### 6.3 Wire Frame Structure (`src/subsystems/lora_tdma/lora_packet.h`)

Total over-the-air frame size for `PKT_TYPE_TELEMETRY` is **24 bytes** (~61.7 ms Time-on-Air at SF7 / 125 kHz):

| Offset | Field | Type | Size | Description |
| :---: | :--- | :--- | :---: | :--- |
| `0` | `id_recipient` | `uint8_t` | 1 B | Destination node ID (`0xFF` = broadcast) |
| `1` | `id_sender` | `uint8_t` | 1 B | Source node ID (`TDMA_NODE_ID`) |
| `2` | `type_paket` | `uint8_t` | 1 B | `0x01` = Ping, `0x02` = Telemetry |
| `3..4` | `flags` | `uint16_t` | 2 B | Bit 0: `GPS_FIX`, Bit 1: `PPS_LOCK`, Bit 2: `BQ_ONLINE`, Bit 3: `RTC_ONLINE` |
| `5` | `num_packet` | `uint8_t` | 1 B | Monotonic sequence counter (`0..255`) |
| `6` | `crc` | `uint8_t` | 1 B | Software CRC-8 (polynomial `0x07`) over header + payload |
| `7` | `payload_len` | `uint8_t` | 1 B | Payload length in bytes (`16` for telemetry) |
| `8..9` | `voltage_mv` | `uint16_t` | 2 B | Battery terminal voltage in mV |
| `10` | `soc_percent` | `uint8_t` | 1 B | Filtered State-of-Charge (`0..100%`) |
| `11` | `eco_mode` | `uint8_t` | 1 B | Active `eco_mode_t` (`0` = Normal, `1` = PowerSave, `2` = Critical) |
| `12..15` | `lat_scaled` | `int32_t` | 4 B | WGS84 Latitude in decimal degrees $	imes 10^6$ |
| `16..19` | `lon_scaled` | `int32_t` | 4 B | WGS84 Longitude in decimal degrees $	imes 10^6$ |
| `20..21` | `temp_deci_c` | `int16_t` | 2 B | Temperature in $0.1^\circ	ext{C}$ (DS18B20 primary, DS3231 fallback) |
| `22` | `sats_used` | `uint8_t` | 1 B | Number of GNSS satellites used in fix |
| `23` | `hard_fault_mask` | `uint8_t` | 1 B | Bitmask of `HARD_FAULT_*` flags (`I2C`, `RTC`, `GPS`, `TEMP`, `RTC_OSF`) |

---

## 7. Build, Flashing & Two-Node Bench Verification

### 7.1 Compilation

```bash
# Clean and build firmware for LoRaAutonomy v1.0.0
pio run -t clean && pio run

# Flash target over USB-UART and open serial monitor
pio run -t upload && pio device monitor -b 115200
```

### 7.2 Two-Node TDMA Synchronization Test

1. Set `#define TDMA_NODE_ID 0` in `include/config.h` and flash **Node 0** (TDMA Slot Master).
2. Set `#define TDMA_NODE_ID 1` in `include/config.h` and flash **Node 1** (TDMA Slave).
3. Power both boards and observe serial logs at `115200` baud:
   - Node 0 transmits in slot `0, 3, 6...`
   - Node 1 synchronizes its slot timer upon receiving Node 0's beacon and transmits in slot `1, 4, 7...`
   - Each receiver validates both hardware LoRa CRC-16 and software CRC-8 before logging battery voltage, SoC, temperature, satellite count, RSSI, and SNR.
