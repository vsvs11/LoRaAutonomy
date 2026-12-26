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

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_log.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "config.h"
#include "drivers/sx127x.h"

#ifndef SX_SPI_HOST
#define SX_SPI_HOST                    SPI3_HOST
#endif

#define REG_FIFO                       0x00
#define REG_OP_MODE                    0x01
#define REG_FRF_MSB                    0x06
#define REG_FRF_MID                    0x07
#define REG_FRF_LSB                    0x08
#define REG_PA_CONFIG                  0x09
#define REG_LNA                        0x0c
#define REG_FIFO_ADDR_PTR              0x0d
#define REG_FIFO_TX_BASE_ADDR          0x0e
#define REG_FIFO_RX_BASE_ADDR          0x0f
#define REG_FIFO_RX_CURRENT_ADDR       0x10
#define REG_IRQ_FLAGS                  0x12
#define REG_RX_NB_BYTES                0x13
#define REG_PKT_SNR_VALUE              0x19
#define REG_PKT_RSSI_VALUE             0x1a
#define REG_MODEM_CONFIG_1             0x1d
#define REG_MODEM_CONFIG_2             0x1e
#define REG_PREAMBLE_MSB               0x20
#define REG_PREAMBLE_LSB               0x21
#define REG_PAYLOAD_LENGTH             0x22
#define REG_MODEM_CONFIG_3             0x26
#define REG_RSSI_WIDEBAND              0x2c
#define REG_DETECTION_OPTIMIZE         0x31
#define REG_DETECTION_THRESHOLD        0x37
#define REG_SYNC_WORD                  0x39
#define REG_DIO_MAPPING_1              0x40
#define REG_VERSION                    0x42

#define MODE_LONG_RANGE_MODE           0x80
#define MODE_SLEEP                     0x00
#define MODE_STDBY                     0x01
#define MODE_TX                        0x03
#define MODE_RX_SINGLE                 0x06

#define TX_TIMEOUT_MS                  5000

static const char *TAG = "sx127x";

static spi_device_handle_t spi_dev        = NULL;
static bool                s_lora_ready   = false;
static uint32_t            __frequency_hz = 433000000UL;
static int                 s_tx_power_dbm = 10;
static int                 s_cur_sf       = 7;
static int                 s_cur_bw_idx   = 7;
static bool                s_cur_crc_on   = true;

void lora_reg_write(int reg, int data) {
    if (spi_dev == NULL) return;
    uint8_t out[2] = { (uint8_t)(0x80 | (reg & 0x7F)), (uint8_t)data };
    uint8_t in[2]  = { 0 };

    spi_transaction_t t = {
        .flags     = 0,
        .length    = 16,
        .tx_buffer = out,
        .rx_buffer = in
    };
    spi_device_polling_transmit(spi_dev, &t);
}

int lora_reg_read(int reg) {
    if (spi_dev == NULL) return 0;
    uint8_t out[2] = { (uint8_t)(reg & 0x7F), 0xFF };
    uint8_t in[2]  = { 0 };

    spi_transaction_t t = {
        .flags     = 0,
        .length    = 16,
        .tx_buffer = out,
        .rx_buffer = in
    };
    spi_device_polling_transmit(spi_dev, &t);
    return in[1];
}

void lora_idle(void) {
    if (spi_dev == NULL) return;
    lora_reg_write(REG_OP_MODE, MODE_LONG_RANGE_MODE | MODE_STDBY);
}

void lora_sleep(void) {
    if (spi_dev == NULL) return;
    lora_reg_write(REG_OP_MODE, MODE_LONG_RANGE_MODE | MODE_SLEEP);
}

void lora_receive(void) {
    if (spi_dev == NULL) return;
    lora_reg_write(REG_OP_MODE, MODE_LONG_RANGE_MODE | MODE_RX_CONTINUOUS);
}

void lora_set_preamble_length(long length) {
    if (spi_dev == NULL) return;
    lora_reg_write(REG_PREAMBLE_MSB, (uint8_t)(length >> 8));
    lora_reg_write(REG_PREAMBLE_LSB, (uint8_t)(length & 0xFF));
}

void lora_set_tx_power(int dbm) {
    if (dbm < 2) dbm = 2;
    if (dbm > 17) dbm = 17;
    s_tx_power_dbm = dbm;
    if (spi_dev == NULL) return;
    /* PA_BOOST pin enabled (bit 7 = 1); OutputPower = dbm - 2 (0..15) */
    uint8_t pa_cfg = (uint8_t)(0x80U | (uint8_t)(dbm - 2));
    lora_reg_write(REG_PA_CONFIG, pa_cfg);
}

int lora_get_tx_power(void) {
    return s_tx_power_dbm;
}

void lora_set_sf(int sf) {
    if (sf < 7) sf = 7;
    if (sf > 12) sf = 12;
    s_cur_sf = sf;
    if (spi_dev == NULL) return;

    lora_idle();
    uint8_t sf_cfg = (uint8_t)(((sf & 0x0F) << 4) | (s_cur_crc_on ? (1 << 2) : 0));
    uint8_t cfg3   = 0x04; /* AGC Auto On */
    if (sf >= 11 && s_cur_bw_idx <= 7) {
        cfg3 |= 0x08;      /* LowDataRateOptimize */
    }
    lora_reg_write(REG_MODEM_CONFIG_2, sf_cfg);
    lora_reg_write(REG_MODEM_CONFIG_3, cfg3);
}

int lora_get_sf(void) {
    return s_cur_sf;
}

void lora_set_freq_hz(uint32_t freq_hz) {
    if (freq_hz < 410000000UL || freq_hz > 525000000UL) return;
    __frequency_hz = freq_hz;
    if (spi_dev == NULL) return;
    uint32_t frf = (uint32_t)(((uint64_t)freq_hz << 19) / 32000000ULL);
    lora_idle();
    lora_reg_write(REG_FRF_MSB, (uint8_t)(frf >> 16));
    lora_reg_write(REG_FRF_MID, (uint8_t)(frf >> 8));
    lora_reg_write(REG_FRF_LSB, (uint8_t)(frf & 0xFF));
}

uint32_t lora_get_freq_hz(void) {
    return __frequency_hz;
}

bool lora_is_initialized(void) {
    return s_lora_ready;
}

int lora_init(const lora_config_t *config) {
    if (config == NULL) {
        return -1;
    }

    gpio_config_t gpio_conf = {
        .pin_bit_mask = (1ULL << SX_RESET_NUM),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE
    };
    gpio_config(&gpio_conf);
    gpio_set_level(SX_RESET_NUM, 0);
    esp_rom_delay_us(200);
    gpio_set_level(SX_RESET_NUM, 1);
    esp_rom_delay_us(10000);

    if (spi_dev == NULL) {
        spi_bus_config_t buscfg = {
            .mosi_io_num     = SX_MOSI_NUM,
            .miso_io_num     = SX_MISO_NUM,
            .sclk_io_num     = SX_SCLK_NUM,
            .quadwp_io_num   = -1,
            .quadhd_io_num   = -1,
            .max_transfer_sz = 260
        };
        esp_err_t err = spi_bus_initialize(SX_SPI_HOST, &buscfg, SPI_DMA_CH_AUTO);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "SPI bus initialization failed: %d", err);
            return -1;
        }

        spi_device_interface_config_t devcfg = {
            .clock_speed_hz = SX_FREQ,
            .mode           = 0,
            .spics_io_num   = SX_CS_NUM,
            .queue_size     = 7
        };
        err = spi_bus_add_device(SX_SPI_HOST, &devcfg, &spi_dev);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "SPI device registration failed: %d", err);
            return -1;
        }
    }

    int ver = lora_reg_read(REG_VERSION);
    if (ver != 0x12) {
        ESP_LOGE(TAG, "SX127x silicon version mismatch (REG_VERSION=0x%02X)", ver);
        return -1;
    }

    __frequency_hz = (config->freq < 10000U)
                     ? (config->freq * 1000000UL)
                     : config->freq;
    s_cur_bw_idx = config->bw_idx;
    s_cur_sf     = config->sf;
    s_cur_crc_on = config->crc_on;

    uint32_t frf = (uint32_t)(((uint64_t)__frequency_hz << 19) / 32000000ULL);
    uint8_t  bw_cr = (uint8_t)(((config->bw_idx & 0x0F) << 4) |
                               (((config->cr_idx - 4) & 0x07) << 1));

    /* Per Semtech datasheet: enter FSK SLEEP before setting LongRangeMode bit */
    lora_reg_write(REG_OP_MODE, MODE_SLEEP);
    esp_rom_delay_us(1000);
    lora_reg_write(REG_OP_MODE, MODE_LONG_RANGE_MODE | MODE_SLEEP);

    lora_reg_write(REG_FRF_MSB, (uint8_t)(frf >> 16));
    lora_reg_write(REG_FRF_MID, (uint8_t)(frf >> 8));
    lora_reg_write(REG_FRF_LSB, (uint8_t)(frf & 0xFF));

    int pwr = (config->tx_power_dbm >= 2 && config->tx_power_dbm <= 17)
              ? config->tx_power_dbm : SX_TX_POWER_DBM;
    lora_set_tx_power(pwr);

    lora_reg_write(REG_MODEM_CONFIG_1, bw_cr);
    lora_set_sf(config->sf);
    lora_reg_write(REG_SYNC_WORD, 0x12);
    lora_reg_write(REG_FIFO_TX_BASE_ADDR, 0x00);
    lora_reg_write(REG_FIFO_RX_BASE_ADDR, 0x00);
    lora_reg_write(REG_IRQ_FLAGS, 0xFF);
    lora_idle();

    s_lora_ready = true;
    return 1;
}

int lora_send_packet(const uint8_t *buf, int size) {
    if (!s_lora_ready || buf == NULL || size <= 0 || size > 255) {
        return -1;
    }

    lora_idle();
    lora_reg_write(REG_IRQ_FLAGS, 0xFF);
    lora_reg_write(REG_FIFO_TX_BASE_ADDR, 0x00);
    lora_reg_write(REG_FIFO_ADDR_PTR, 0x00);

    for (int i = 0; i < size; i++) {
        lora_reg_write(REG_FIFO, buf[i]);
    }
    lora_reg_write(REG_PAYLOAD_LENGTH, size);
    lora_reg_write(REG_OP_MODE, MODE_LONG_RANGE_MODE | MODE_TX);

    int elapsed_us = 0;
    int yield_acc_us = 0;
    while ((lora_reg_read(REG_IRQ_FLAGS) & IRQ_TX_DONE_MASK) == 0) {
        if (yield_acc_us >= 20000) {
            vTaskDelay(1);
            elapsed_us += 10000;
            yield_acc_us = 0;
        } else {
            esp_rom_delay_us(200);
            elapsed_us += 200;
            yield_acc_us += 200;
        }
        if (elapsed_us >= (TX_TIMEOUT_MS * 1000)) {
            ESP_LOGE(TAG, "TX timeout");
            lora_idle();
            lora_reg_write(REG_IRQ_FLAGS, 0xFF);
            return -1;
        }
    }

    lora_reg_write(REG_IRQ_FLAGS, IRQ_TX_DONE_MASK);
    return size;
}

int lora_receive_packet(uint8_t *buf, int size) {
    if (!s_lora_ready || buf == NULL || size <= 0) {
        return -1;
    }

    int irq = lora_reg_read(REG_IRQ_FLAGS);
    if ((irq & IRQ_RX_DONE_MASK) == 0) {
        return 0;
    }

    lora_reg_write(REG_IRQ_FLAGS, irq);

    if ((irq & IRQ_PAYLOAD_CRC_ERROR_MASK) != 0) {
        return -1;
    }

    lora_reg_write(REG_FIFO_ADDR_PTR, lora_reg_read(REG_FIFO_RX_CURRENT_ADDR));

    int len = lora_reg_read(REG_RX_NB_BYTES);
    if (len > size) len = size;

    for (int i = 0; i < len; i++) {
        buf[i] = (uint8_t)lora_reg_read(REG_FIFO);
    }
    return len;
}

int lora_packet_rssi(void) {
    if (!s_lora_ready) return -150;
    return lora_reg_read(REG_PKT_RSSI_VALUE) - (__frequency_hz < 868000000UL ? 164 : 157);
}

float lora_packet_snr(void) {
    if (!s_lora_ready) return 0.0f;
    return ((int8_t)lora_reg_read(REG_PKT_SNR_VALUE)) * 0.25f;
}

void lora_close(void) {
    lora_sleep();
}

void lora_start_rx_continuous(void) {
    if (!s_lora_ready) return;
    lora_idle();
    lora_reg_write(REG_IRQ_FLAGS, 0xFF);
    lora_reg_write(REG_DIO_MAPPING_1, DIO0_RX_DONE);
    lora_reg_write(REG_FIFO_RX_BASE_ADDR, 0x00);
    lora_reg_write(REG_FIFO_ADDR_PTR, 0x00);
    lora_reg_write(REG_OP_MODE, MODE_LONG_RANGE_MODE | MODE_RX_CONTINUOUS);
}

int lora_send_packet_async(const uint8_t *buf, int size) {
    if (!s_lora_ready || buf == NULL || size <= 0 || size > 255) {
        return -1;
    }

    lora_idle();
    lora_reg_write(REG_IRQ_FLAGS, 0xFF);
    lora_reg_write(REG_DIO_MAPPING_1, DIO0_TX_DONE);

    lora_reg_write(REG_FIFO_TX_BASE_ADDR, 0x00);
    lora_reg_write(REG_FIFO_ADDR_PTR, 0x00);
    for (int i = 0; i < size; i++) {
        lora_reg_write(REG_FIFO, buf[i]);
    }
    lora_reg_write(REG_PAYLOAD_LENGTH, size);
    lora_reg_write(REG_OP_MODE, MODE_LONG_RANGE_MODE | MODE_TX);
    return size;
}
