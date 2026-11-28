# LoRaAutonomy v0.9.1-beta

> A lightweight, modular operating environment and self-organizing dynamic TDMA mesh networking stack for ESP32 microcontrollers running FreeRTOS / ESP-IDF.

[![License: Apache 2.0](https://img.shields.io/badge/License-Apache_2.0-blue.svg)](LICENSE)
[![Platform](https://img.shields.io/badge/Platform-ESP--IDF%20%7C%20FreeRTOS-green.svg)](https://github.com/espressif/esp-idf)
[![Version](https://img.shields.io/badge/Release-v0.9.1--beta-orange.svg)]()

---

## What's New in v0.9.1-beta

- **Brownout & Cyclic Reboot Fix (`ECO` Power-Rail Arbiter):** Early MOSFET clamping (`IO33` OFF at boot), staggered task bring-up (`BOOT_STAGGER_MS = 350 ms`), bench-safe default SX127x TX power (`10 dBm`), and strict mutual exclusion between GNSS acquisition and LoRa RF transmission on the 3.3V LDO.
- **Zero-Config Dynamic Mesh TDMA (`D-TDMA`):** Flash the identical firmware binary onto 2 to 12+ boards. Each board derives a unique `NodeID` from its ESP32 factory MAC, passively discovers existing clusters (`LISTEN -> SYNCED / MASTER`), dynamically claims free TDMA slots from a 16-bit `slot_bitmap`, automatically **merges** independently started clusters, resolves slot collisions, handles master failover elections, and relays multi-hop messages (`TTL` + deduplication cache).
- **Diagnostics Engine (`diag.c`):** Captures reset reason (`POWERON`, `BROWNOUT`, `PANIC`, `WDT`), per-task stack high-water marks, live RF/Mesh/I2C/ECO counters, and a 24-entry timestamped system event ring buffer.
- **Interactive Beta UART CLI (`cli.c`):** Connect over USB-UART (`115200` baud) to inspect dashboards (`status`, `tasks`, `mesh`, `peers`, `events`), scan I2C (`i2c scan`), send mesh messages (`send all hello`), tune TX power/SF live (`lora power 14`, `lora sf 9`), trigger safe GNSS sync (`gps sync`), and adjust log verbosity (`log 2`).

---

## Project Structure

```text
├── docs/
│   ├── MANUAL_v0.9.1-beta.md         # Full technical reference manual (Markdown)
│   └── MANUAL_v0.9.1-beta.pdf        # Printable technical manual (PDF)
├── include/
│   └── config.h                      # Board pinout, power arbiter & D-TDMA parameters
├── src/
│   ├── drivers/
│   │   ├── atgm336h.c / .h           # ATGM336H GNSS & FPU-safe 1PPS driver
│   │   ├── bq27441_g1.c / .h         # TI BQ27441-G1 fuel gauge HAL driver
│   │   ├── ds18b20.c / .h            # DS18B20 1-Wire CRC-8 temperature driver
│   │   ├── ds3231.c / .h             # DS3231 TCXO RTC driver
│   │   ├── font5x7.h                 # 5x7 ASCII bitmap font
│   │   ├── i2c_bus.c / .h            # Thread-safe shared I2C0 bus & scanner
│   │   ├── ili9341.c / .h            # ILI9341 SPI bench display driver
│   │   └── sx127x.c / .h             # Semtech SX127x LoRa driver (live TX/SF)
│   ├── subsystems/
│   │   ├── core/
│   │   │   ├── cli.c / .h            # Interactive UART CLI terminal (beta)
│   │   │   ├── diag.c / .h           # Diagnostics counters & event ring buffer
│   │   │   └── watchdog.c / .h       # EventGroup supervisor & TPL5010 strobe
│   │   ├── eco/
│   │   │   └── eco.c / .h            # Battery policy & smart power-rail arbiter
│   │   ├── hard/
│   │   │   └── hard.c / .h           # Early rail clamp, RTC sync & sensor manager
│   │   └── lora_tdma/
│   │       ├── lora_packet.h         # 15-byte mesh header & telemetry structs
│   │       ├── lora_tasks.c / .h     # Thread-safe binary TX priority queue
│   │       ├── mesh.c / .h           # Dynamic auto-joining & auto-merging D-TDMA
│   │       └── tdma.c / .h           # Slotted transceiver loop & DIO0 ISR
│   ├── CMakeLists.txt
│   ├── kernel.c / .h                 # Subsystem task registry & stack inspection
│   ├── subsystems.h                  # Subsystem masks, ECO & rail state enums
│   └── main.c                        # Staggered bootloader & subsystem launcher
├── LICENSE                           # Apache License 2.0
├── platformio.ini                    # PlatformIO build configuration
└── README.md
```

---

## Build, Flash & Connect to UART CLI

```bash
pio run -t clean && pio run
pio run -t upload && pio device monitor -b 115200
```

Once booted, type `help` or `status` in the serial monitor (tip: type `log 2` to mute info logs while typing commands).

---

## License

Copyright 2026 `vsvs11`. Distributed under the **Apache License 2.0**. See [LICENSE](LICENSE).
