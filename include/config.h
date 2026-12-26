/*
 * Copyright 2026 vsvs11
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

#include "driver/spi_master.h"
#include "hal/i2c_types.h"
#include "driver/uart.h"

#define LORA_AUTONOMY_VERSION       "0.9.1-beta"

#if defined(LORAAUTONOMY_V1_0)

    #define BOARD_NAME              "LoRaAutonomy_v1.0.0"

    /* Boot power-sequencing stagger to protect 3.3V LDO from inrush brownout */
    #define BOOT_STAGGER_MS         350

    /* Kernel & software/hardware watchdog configuration */
    #define SUBSYS_COUNT            4
    #define HEARTBEAT_TIMEOUT_MS    6000
    #define TASKS_MAX               16
    #define WDT_TPL_DONE_NUM        32    /* Set GPIO for external TPL5010 DONE pin if populated */

    /* Shared I2C0 bus (BQ27441-G1 + DS3231) */
    #define I2C_BUS_PORT            I2C_NUM_0
    #define I2C_SDA_NUM             21
    #define I2C_SCL_NUM             22
    #define I2C_FREQ_HZ             100000

    #define BQ_SCL_NUM              I2C_SCL_NUM
    #define BQ_SDA_NUM              I2C_SDA_NUM
    #define BQ_I2C_FREQ             I2C_FREQ_HZ
    #define DS_SCL_NUM              I2C_SCL_NUM
    #define DS_SDA_NUM              I2C_SDA_NUM
    #define DS_I2C_FREQ             I2C_FREQ_HZ

    /* Semtech SX127x RF transceiver (VSPI / SPI3_HOST) */
    #define SX_SPI_HOST             SPI3_HOST
    #define SX_MOSI_NUM             23
    #define SX_MISO_NUM             19
    #define SX_SCLK_NUM             18
    #define SX_RESET_NUM            14
    #define SX_CS_NUM               5
    #define SX_DIO0_NUM             12
    #define SX_PWR_MOSFET_NUM       17
    #define SX_PWR_ACTIVE_LEVEL     0
    #define SD_PWR_MOSFET_NUM       25
    #define SX_FREQ                 4000000
    #define SX_DEFAULT_FREQ_MHZ     433
    #define SX_DEFAULT_BW_IDX       7       /* 125 kHz */
    #define SX_DEFAULT_CR_IDX       5       /* 4/5 */
    #define SX_DEFAULT_SF           7       /* SF7 */
    #define SX_TX_POWER_DBM         10      /* Bench-safe 10 dBm (range 2..17 dBm) */

    /* ATGM336H GNSS receiver & power-gating MOSFET */
    #define ATGM_UART_PORT          UART_NUM_1
    #define ATGM_TX_NUM             26
    #define ATGM_RX_NUM             27
    #define ATGM_PPS_NUM            13
    #define ATGM_PWR_MOSFET_NUM     33
    #define ATGM_PWR_ACTIVE_LEVEL   0       /* 1 = active-HIGH gate drive; 0 = active-LOW P-MOS */
    #define ATGM_RESET_NUM          (-1)
    #define ATGM_ONOFF_NUM          (-1)
    #define ATGM_RX_BUF_SIZE        2048

    /* DS18B20 1-Wire external temperature sensor */
    #define DS18B20_PIN             4

    /* Optional ILI9341 bench debug display (HSPI / SPI2_HOST)
     * NOTE: GPIO 6..11 are reserved for ESP32 internal SPI flash; IO33 is GPS MOSFET. */
    #define DISP_SPI_HOST           SPI2_HOST
    #define DISP_MOSI_NUM           (-1)
    #define DISP_SCLK_NUM           (-1)
    #define DISP_CS_NUM             (-1)
    #define DISP_DC_NUM             (-1)
    #define DISP_RESET_NUM          (-1)
    #define DISP_MAX_TRANSFER_SZ    15000
    #define DISP_FREQ               26000000

    /* ECO subsystem: 1S Li-Ion profile, hysteresis thresholds & power arbiter */
    #define ECO_BAT_CAP_MAH         2000
    #define ECO_BAT_ENERGY_MWH      7400
    #define ECO_BAT_TERM_MV         3200
    #define ECO_BAT_TAPER_MA        100
    #define ECO_POLL_PERIOD_MS      2000

    /* Power-rail mutual exclusion: prevents GNSS + LoRa TX brownout on 3.3V LDO */
    #define ECO_GNSS_BOOT_ENABLE        0       /* 0 = keep GNSS OFF during boot */
    #define ECO_GNSS_RF_COEXIST_ALLOW   0       /* 0 = suspend RF TX while GNSS rail is active */
    #define ECO_GNSS_SYNC_INTERVAL_SEC  3600    /* Periodic GNSS->RTC calibration interval */
    #define ECO_GNSS_LEASE_MAX_SEC      120     /* Max GNSS acquisition lease duration */
    #define ECO_RAIL_SETTLE_MS          120     /* Rail settling guard delay between switches */

    #define ECO_SAVE_ENTER_SOC      25
    #define ECO_SAVE_EXIT_SOC       32
    #define ECO_SAVE_ENTER_MV       3500
    #define ECO_SAVE_EXIT_MV        3600

    #define ECO_CRIT_ENTER_SOC      10
    #define ECO_CRIT_EXIT_SOC       15
    #define ECO_CRIT_ENTER_MV       3300
    #define ECO_CRIT_EXIT_MV        3420

    /* HARD subsystem polling intervals */
    #define HARD_POLL_PERIOD_MS     1000
    #define HARD_RTC_RESYNC_SEC     3600

    /* Dynamic Mesh TDMA (D-TDMA) protocol parameters (supports up to 16 nodes) */
    #define TDMA_NODE_ID_OVERRIDE   0       /* 0 = auto-derive unique ID (1..254) from factory MAC */
    #define TDMA_MAX_SLOTS          12      /* Active slots per superframe (up to 16) */
    #define TDMA_SLOT_US            300000ULL /* 300 ms per slot -> 3.6 s superframe */
    #define TDMA_LISTEN_SUPERFRAMES 2       /* Passive discovery superframes before master election */
    #define TDMA_MASTER_TIMEOUT_SF  4       /* Missed superframes before failover election */
    #define TDMA_PEER_TIMEOUT_MS    30000   /* Neighbor expiration timeout */
    #define TDMA_DEFAULT_TTL        2       /* Controlled multi-hop relay TTL */
    #define TDMA_DEDUP_SIZE         32      /* Packet deduplication ring buffer size */

    /* Interactive UART CLI terminal */
    #define CLI_UART_PORT           UART_NUM_0
    #define CLI_LINE_MAX            160
    #define CLI_TASK_STACK          16384

#elif defined(LILYGO_T3_V1_6_1)

    #define BOARD_NAME              "LILYGO_T3_V1.6.1"

    /* Boot power-sequencing stagger */
    #define BOOT_STAGGER_MS         200

    /* Kernel & software watchdog configuration */
    #define SUBSYS_COUNT            4
    #define HEARTBEAT_TIMEOUT_MS    6000
    #define TASKS_MAX               16
    #define WDT_TPL_DONE_NUM        (-1)

    /* Shared I2C0 bus (optional SSD1306 / external sensors) */
    #define I2C_BUS_PORT            I2C_NUM_0
    #define I2C_SDA_NUM             21
    #define I2C_SCL_NUM             22
    #define I2C_FREQ_HZ             100000

    #define BQ_SCL_NUM              I2C_SCL_NUM
    #define BQ_SDA_NUM              I2C_SDA_NUM
    #define BQ_I2C_FREQ             I2C_FREQ_HZ
    #define DS_SCL_NUM              I2C_SCL_NUM
    #define DS_SDA_NUM              I2C_SDA_NUM
    #define DS_I2C_FREQ             I2C_FREQ_HZ

    /* Semtech SX1278 433 MHz on LILYGO T3 v1.6.1 (VSPI / SPI3_HOST) */
    #define SX_SPI_HOST             SPI3_HOST
    #define SX_MOSI_NUM             27
    #define SX_MISO_NUM             19
    #define SX_SCLK_NUM             5
    #define SX_RESET_NUM            23
    #define SX_CS_NUM               18
    #define SX_DIO0_NUM             26
    #define SX_PWR_MOSFET_NUM       (-1)
    #define SX_PWR_ACTIVE_LEVEL     0
    #define SD_PWR_MOSFET_NUM       (-1)
    #define SX_FREQ                 4000000
    #define SX_DEFAULT_FREQ_MHZ     433
    #define SX_DEFAULT_BW_IDX       7       /* 125 kHz */
    #define SX_DEFAULT_CR_IDX       5       /* 4/5 */
    #define SX_DEFAULT_SF           7       /* SF7 */
    #define SX_TX_POWER_DBM         10

    /* No onboard GNSS on T3 v1.6.1 */
    #define ATGM_UART_PORT          UART_NUM_1
    #define ATGM_TX_NUM             (-1)
    #define ATGM_RX_NUM             (-1)
    #define ATGM_PPS_NUM            (-1)
    #define ATGM_PWR_MOSFET_NUM     (-1)
    #define ATGM_PWR_ACTIVE_LEVEL   0
    #define ATGM_RESET_NUM          (-1)
    #define ATGM_ONOFF_NUM          (-1)
    #define ATGM_RX_BUF_SIZE        1024

    #define DS18B20_PIN             4

    #define DISP_SPI_HOST           SPI2_HOST
    #define DISP_MOSI_NUM           (-1)
    #define DISP_SCLK_NUM           (-1)
    #define DISP_CS_NUM             (-1)
    #define DISP_DC_NUM             (-1)
    #define DISP_RESET_NUM          (-1)
    #define DISP_MAX_TRANSFER_SZ    15000
    #define DISP_FREQ               26000000

    /* ECO profile */
    #define ECO_BAT_CAP_MAH         2000
    #define ECO_BAT_ENERGY_MWH      7400
    #define ECO_BAT_TERM_MV         3200
    #define ECO_BAT_TAPER_MA        100
    #define ECO_POLL_PERIOD_MS      2000
    #define ECO_GNSS_BOOT_ENABLE        0
    #define ECO_GNSS_RF_COEXIST_ALLOW   0
    #define ECO_GNSS_SYNC_INTERVAL_SEC  3600
    #define ECO_GNSS_LEASE_MAX_SEC      120
    #define ECO_RAIL_SETTLE_MS          120
    #define ECO_SAVE_ENTER_SOC      25
    #define ECO_SAVE_EXIT_SOC       32
    #define ECO_SAVE_ENTER_MV       3500
    #define ECO_SAVE_EXIT_MV        3600
    #define ECO_CRIT_ENTER_SOC      10
    #define ECO_CRIT_EXIT_SOC       15
    #define ECO_CRIT_ENTER_MV       3300
    #define ECO_CRIT_EXIT_MV        3420

    #define HARD_POLL_PERIOD_MS     1000
    #define HARD_RTC_RESYNC_SEC     3600

    /* Dynamic Mesh TDMA (D-TDMA) */
    #define TDMA_NODE_ID_OVERRIDE   0
    #define TDMA_MAX_SLOTS          12
    #define TDMA_SLOT_US            300000ULL
    #define TDMA_LISTEN_SUPERFRAMES 2
    #define TDMA_MASTER_TIMEOUT_SF  4
    #define TDMA_PEER_TIMEOUT_MS    30000
    #define TDMA_DEFAULT_TTL        2
    #define TDMA_DEDUP_SIZE         32

    /* Interactive UART CLI */
    #define CLI_UART_PORT           UART_NUM_0
    #define CLI_LINE_MAX            160
    #define CLI_TASK_STACK          4096

#elif defined(ESP32_SX1278_DIY)

    #define BOARD_NAME              "ESP32_SX1278_DIY"
    #define BOOT_STAGGER_MS         200
    #define SUBSYS_COUNT            4
    #define HEARTBEAT_TIMEOUT_MS    6000
    #define TASKS_MAX               16
    #define WDT_TPL_DONE_NUM        (-1)

    #define I2C_BUS_PORT            I2C_NUM_0
    #define I2C_SDA_NUM             21
    #define I2C_SCL_NUM             22
    #define I2C_FREQ_HZ             100000
    #define BQ_SCL_NUM              I2C_SCL_NUM
    #define BQ_SDA_NUM              I2C_SDA_NUM
    #define BQ_I2C_FREQ             I2C_FREQ_HZ
    #define DS_SCL_NUM              I2C_SCL_NUM
    #define DS_SDA_NUM              I2C_SDA_NUM
    #define DS_I2C_FREQ             I2C_FREQ_HZ

    /* DIY ESP32 + RA-02 / XL1278 (433 MHz, VSPI / SPI3_HOST, safe DIO0=IO26) */
    #define SX_SPI_HOST             SPI3_HOST
    #define SX_MOSI_NUM             23
    #define SX_MISO_NUM             19
    #define SX_SCLK_NUM             18
    #define SX_RESET_NUM            14
    #define SX_CS_NUM               5
    #define SX_DIO0_NUM             26
    #define SX_PWR_MOSFET_NUM       (-1)
    #define SX_PWR_ACTIVE_LEVEL     0
    #define SD_PWR_MOSFET_NUM       (-1)
    #define SX_FREQ                 4000000
    #define SX_DEFAULT_FREQ_MHZ     433
    #define SX_DEFAULT_BW_IDX       7
    #define SX_DEFAULT_CR_IDX       5
    #define SX_DEFAULT_SF           7
    #define SX_TX_POWER_DBM         10

    #define ATGM_UART_PORT          UART_NUM_1
    #define ATGM_TX_NUM             (-1)
    #define ATGM_RX_NUM             (-1)
    #define ATGM_PPS_NUM            (-1)
    #define ATGM_PWR_MOSFET_NUM     (-1)
    #define ATGM_PWR_ACTIVE_LEVEL   0
    #define ATGM_RESET_NUM          (-1)
    #define ATGM_ONOFF_NUM          (-1)
    #define ATGM_RX_BUF_SIZE        1024
    #define DS18B20_PIN             (-1)

    #define DISP_SPI_HOST           SPI2_HOST
    #define DISP_MOSI_NUM           (-1)
    #define DISP_SCLK_NUM           (-1)
    #define DISP_CS_NUM             (-1)
    #define DISP_DC_NUM             (-1)
    #define DISP_RESET_NUM          (-1)
    #define DISP_MAX_TRANSFER_SZ    15000
    #define DISP_FREQ               26000000

    #define ECO_BAT_CAP_MAH         2000
    #define ECO_BAT_ENERGY_MWH      7400
    #define ECO_BAT_TERM_MV         3200
    #define ECO_BAT_TAPER_MA        100
    #define ECO_POLL_PERIOD_MS      2000
    #define ECO_GNSS_BOOT_ENABLE        0
    #define ECO_GNSS_RF_COEXIST_ALLOW   0
    #define ECO_GNSS_SYNC_INTERVAL_SEC  3600
    #define ECO_GNSS_LEASE_MAX_SEC      120
    #define ECO_RAIL_SETTLE_MS          120
    #define ECO_SAVE_ENTER_SOC      25
    #define ECO_SAVE_EXIT_SOC       32
    #define ECO_SAVE_ENTER_MV       3500
    #define ECO_SAVE_EXIT_MV        3600
    #define ECO_CRIT_ENTER_SOC      10
    #define ECO_CRIT_EXIT_SOC       15
    #define ECO_CRIT_ENTER_MV       3300
    #define ECO_CRIT_EXIT_MV        3420

    #define HARD_POLL_PERIOD_MS     1000
    #define HARD_RTC_RESYNC_SEC     3600

    #define TDMA_NODE_ID_OVERRIDE   0
    #define TDMA_MAX_SLOTS          12
    #define TDMA_SLOT_US            300000ULL
    #define TDMA_LISTEN_SUPERFRAMES 2
    #define TDMA_MASTER_TIMEOUT_SF  4
    #define TDMA_PEER_TIMEOUT_MS    30000
    #define TDMA_DEFAULT_TTL        2
    #define TDMA_DEDUP_SIZE         32

    #define CLI_UART_PORT           UART_NUM_0
    #define CLI_LINE_MAX            160
    #define CLI_TASK_STACK          16384
    #define WIFI_AUTOSTART          1

#elif defined(ESP32C6_SX1278_DIY)

    #define BOARD_NAME              "ESP32C6_SX1278_DIY"
    #define BOOT_STAGGER_MS         200
    #define SUBSYS_COUNT            4
    #define HEARTBEAT_TIMEOUT_MS    6000
    #define TASKS_MAX               16
    #define WDT_TPL_DONE_NUM        (-1)

    #define I2C_BUS_PORT            I2C_NUM_0
    #define I2C_SDA_NUM             21
    #define I2C_SCL_NUM             22
    #define I2C_FREQ_HZ             100000
    #define BQ_SCL_NUM              I2C_SCL_NUM
    #define BQ_SDA_NUM              I2C_SDA_NUM
    #define BQ_I2C_FREQ             I2C_FREQ_HZ
    #define DS_SCL_NUM              I2C_SCL_NUM
    #define DS_SDA_NUM              I2C_SDA_NUM
    #define DS_I2C_FREQ             I2C_FREQ_HZ

    /* DIY ESP32-C6 (RISC-V) + XL1278 / RA-02 (433 MHz, FSPI / SPI2_HOST) */
    #define SX_SPI_HOST             SPI2_HOST
    #define SX_MOSI_NUM             7
    #define SX_MISO_NUM             2
    #define SX_SCLK_NUM             6
    #define SX_RESET_NUM            19
    #define SX_CS_NUM               18
    #define SX_DIO0_NUM             20
    #define SX_PWR_MOSFET_NUM       (-1)
    #define SX_PWR_ACTIVE_LEVEL     0
    #define SD_PWR_MOSFET_NUM       (-1)
    #define SX_FREQ                 4000000
    #define SX_DEFAULT_FREQ_MHZ     433
    #define SX_DEFAULT_BW_IDX       7
    #define SX_DEFAULT_CR_IDX       5
    #define SX_DEFAULT_SF           7
    #define SX_TX_POWER_DBM         10

    #define ATGM_UART_PORT          UART_NUM_1
    #define ATGM_TX_NUM             (-1)
    #define ATGM_RX_NUM             (-1)
    #define ATGM_PPS_NUM            (-1)
    #define ATGM_PWR_MOSFET_NUM     (-1)
    #define ATGM_PWR_ACTIVE_LEVEL   0
    #define ATGM_RESET_NUM          (-1)
    #define ATGM_ONOFF_NUM          (-1)
    #define ATGM_RX_BUF_SIZE        1024
    #define DS18B20_PIN             (-1)

    #define DISP_SPI_HOST           SPI2_HOST
    #define DISP_MOSI_NUM           (-1)
    #define DISP_SCLK_NUM           (-1)
    #define DISP_CS_NUM             (-1)
    #define DISP_DC_NUM             (-1)
    #define DISP_RESET_NUM          (-1)
    #define DISP_MAX_TRANSFER_SZ    15000
    #define DISP_FREQ               26000000

    #define ECO_BAT_CAP_MAH         2000
    #define ECO_BAT_ENERGY_MWH      7400
    #define ECO_BAT_TERM_MV         3200
    #define ECO_BAT_TAPER_MA        100
    #define ECO_POLL_PERIOD_MS      2000
    #define ECO_GNSS_BOOT_ENABLE        0
    #define ECO_GNSS_RF_COEXIST_ALLOW   0
    #define ECO_GNSS_SYNC_INTERVAL_SEC  3600
    #define ECO_GNSS_LEASE_MAX_SEC      120
    #define ECO_RAIL_SETTLE_MS          120
    #define ECO_SAVE_ENTER_SOC      25
    #define ECO_SAVE_EXIT_SOC       32
    #define ECO_SAVE_ENTER_MV       3500
    #define ECO_SAVE_EXIT_MV        3600
    #define ECO_CRIT_ENTER_SOC      10
    #define ECO_CRIT_EXIT_SOC       15
    #define ECO_CRIT_ENTER_MV       3300
    #define ECO_CRIT_EXIT_MV        3420

    #define HARD_POLL_PERIOD_MS     1000
    #define HARD_RTC_RESYNC_SEC     3600

    #define TDMA_NODE_ID_OVERRIDE   0
    #define TDMA_MAX_SLOTS          12
    #define TDMA_SLOT_US            300000ULL
    #define TDMA_LISTEN_SUPERFRAMES 2
    #define TDMA_MASTER_TIMEOUT_SF  4
    #define TDMA_PEER_TIMEOUT_MS    30000
    #define TDMA_DEFAULT_TTL        2
    #define TDMA_DEDUP_SIZE         32

    #define CLI_UART_PORT           UART_NUM_0
    #define CLI_LINE_MAX            160
    #define CLI_TASK_STACK          16384
    #define WIFI_AUTOSTART          1

#else
    #error "No target board defined! Use -DLORAAUTONOMY_V1_0, -DLILYGO_T3_V1_6_1, -DESP32_SX1278_DIY, or -DESP32C6_SX1278_DIY"
#endif

/* Standardized DinGrid D-FTDMA operating modes (all boards) */
#define DG_MODE_OFF             0
#define DG_MODE_SHADOW          1   /* Telemetry + Kalman/Markov/Logs, RF unchanged */
#define DG_MODE_ADAPT_PWR       2   /* Active TX power & SF control */
#define DG_MODE_ACTIVE_FULL     3   /* Full D-FTDMA (TX power + SF + FDMA channel) */
#define DG_DEFAULT_MODE         DG_MODE_SHADOW
