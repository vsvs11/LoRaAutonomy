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

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define DIO0_RX_DONE                   0x00  /* DIO0 -> RxDone */
#define DIO0_TX_DONE                   0x40  /* DIO0 -> TxDone */

#define MODE_RX_CONTINUOUS             0x05
#define IRQ_TX_DONE_MASK               0x08
#define IRQ_PAYLOAD_CRC_ERROR_MASK     0x20
#define IRQ_RX_DONE_MASK               0x40

typedef struct {
    uint32_t freq;          /* Frequency in MHz (e.g. 433) or Hz (e.g. 433000000) */
    int      bw_idx;        /* 0..9 (7 = 125 kHz) */
    int      cr_idx;        /* 5..8 (5 = 4/5) */
    int      sf;            /* 7..12 */
    int      tx_power_dbm;  /* PA_BOOST TX power: 2..17 dBm (default 10 dBm) */
    bool     crc_on;
} lora_config_t;

void  lora_reg_write(int reg, int data);
int   lora_reg_read(int reg);
void  lora_idle(void);
void  lora_sleep(void);
void  lora_receive(void);
void  lora_set_preamble_length(long length);
void  lora_set_tx_power(int dbm);
int   lora_get_tx_power(void);
void  lora_set_sf(int sf);
int   lora_get_sf(void);
void  lora_set_freq_hz(uint32_t freq_hz);
uint32_t lora_get_freq_hz(void);
bool  lora_is_initialized(void);
int   lora_init(const lora_config_t *config);
int   lora_send_packet(const uint8_t *buf, int size);
int   lora_receive_packet(uint8_t *buf, int size);
int   lora_packet_rssi(void);
float lora_packet_snr(void);
void  lora_close(void);
void  lora_start_rx_continuous(void);
int   lora_send_packet_async(const uint8_t *buf, int size);
