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

#include "subsystems/lora_tdma/tdma.h"
#include "subsystems/lora_tdma/mesh.h"
#include "subsystems/lora_tdma/lora_packet.h"
#include "subsystems/core/watchdog.h"
#include "subsystems/core/diag.h"
#include "drivers/sx127x.h"
#include "config.h"

#include "esp_timer.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdint.h>
#include <string.h>
#include <stdbool.h>

#define EVT_SLOT_TICK    (1UL << 0)
#define EVT_DIO0_IRQ     (1UL << 1)
#define EVT_RF_CTRL      (1UL << 2)

static const char *TAG = "subsys_tdma";

static TaskHandle_t       s_tdma_task_hdl = NULL;
static esp_timer_handle_t s_slot_timer    = NULL;
static volatile uint32_t  s_current_slot  = 0;
static volatile bool      s_rf_suspend_req= false;
static volatile bool      s_rf_suspended  = false;
static volatile int       s_req_tx_power  = -1;
static volatile int       s_req_sf        = -1;
static volatile int       s_req_freq_khz  = -1;
static volatile bool      s_hopping_en    = false;
static volatile uint8_t   s_hop_ch        = 0;
static volatile uint32_t  s_hop_count     = 0;
static bool               s_tx_in_flight  = false;
static uint32_t           s_tx_debug_left = 5;

/* Clean D-FTDMA hopping channel set (avoids congested 433.000 MHz -60 dBm floor) */
static const uint32_t k_dftdma_freqs_hz[4] = {
    433125000UL, 433875000UL, 434000000UL, 434125000UL
};

static void IRAM_ATTR gpio_isr_handler(void *arg) {
    (void)arg;
    BaseType_t woken = pdFALSE;
    if (s_tdma_task_hdl != NULL) {
        xTaskNotifyFromISR(s_tdma_task_hdl, EVT_DIO0_IRQ, eSetBits, &woken);
        if (woken == pdTRUE) {
            portYIELD_FROM_ISR();
        }
    }
}

static void slot_timer_callback(void *arg) {
    (void)arg;
    if (s_tdma_task_hdl != NULL) {
        xTaskNotify(s_tdma_task_hdl, EVT_SLOT_TICK, eSetBits);
    }
}

void tdma_set_rf_suspend(bool suspend) {
    s_rf_suspend_req = suspend;
    if (s_tdma_task_hdl != NULL) {
        xTaskNotify(s_tdma_task_hdl, EVT_RF_CTRL, eSetBits);
        if (xTaskGetCurrentTaskHandle() != s_tdma_task_hdl) {
            int wait_ms = 0;
            while (s_rf_suspended != suspend && wait_ms < 1000) {
                vTaskDelay(1);
                wait_ms += 10;
            }
        }
    }
}

bool tdma_is_rf_suspended(void) {
    return s_rf_suspended || s_rf_suspend_req;
}

int tdma_set_tx_power(int dbm) {
    if (dbm < 2 || dbm > 17 || !lora_is_initialized()) return -1;
    s_req_tx_power = dbm;
    if (s_tdma_task_hdl != NULL) {
        xTaskNotify(s_tdma_task_hdl, EVT_RF_CTRL, eSetBits);
    }
    return 0;
}

int tdma_set_sf(int sf) {
    if (sf < 7 || sf > 12 || !lora_is_initialized()) return -1;
    s_req_sf = sf;
    if (s_tdma_task_hdl != NULL) {
        xTaskNotify(s_tdma_task_hdl, EVT_RF_CTRL, eSetBits);
    }
    return 0;
}

void tdma_set_hopping(bool enable) {
    s_hopping_en = enable;
    if (!enable && s_tdma_task_hdl != NULL) {
        s_req_freq_khz = 433125;
        xTaskNotify(s_tdma_task_hdl, EVT_RF_CTRL, eSetBits);
    }
}

bool tdma_is_hopping(void) {
    return s_hopping_en;
}

void tdma_set_freq_khz(uint32_t freq_khz) {
    if (freq_khz < 410000U || freq_khz > 525000U) return;
    s_req_freq_khz = (int)freq_khz;
    if (s_tdma_task_hdl != NULL) {
        xTaskNotify(s_tdma_task_hdl, EVT_RF_CTRL, eSetBits);
    }
}

uint8_t tdma_get_hop_channel(void) {
    return s_hop_ch;
}

uint32_t tdma_get_hop_count(void) {
    return s_hop_count;
}

uint32_t tdma_get_current_slot(void) {
    return s_current_slot;
}

static void apply_rf_ctrl_in_task(void) {
    if (s_req_tx_power >= 2) {
        int pwr = s_req_tx_power;
        s_req_tx_power = -1;
        lora_set_tx_power(pwr);
        diag_event_push("tdma", "TX power -> %d dBm", pwr);
    }
    if (s_req_sf >= 7) {
        int sf = s_req_sf;
        s_req_sf = -1;
        lora_set_sf(sf);
        if (!s_rf_suspended) lora_start_rx_continuous();
        diag_event_push("tdma", "SF -> SF%d", sf);
    }
    if (s_req_freq_khz > 0) {
        uint32_t fhz = (uint32_t)s_req_freq_khz * 1000UL;
        s_req_freq_khz = -1;
        lora_set_freq_hz(fhz);
        if (!s_rf_suspended) lora_start_rx_continuous();
        diag_event_push("tdma", "FREQ -> %lu Hz", (unsigned long)fhz);
    }

    if (s_rf_suspend_req && !s_rf_suspended) {
        if (s_slot_timer) esp_timer_stop(s_slot_timer);
        lora_sleep();
        s_rf_suspended = true;
        mesh_set_suspended(true);
        ESP_LOGI(TAG, "RF suspended (SX127x in SLEEP)");
    } else if (!s_rf_suspend_req && s_rf_suspended) {
        lora_idle();
        lora_start_rx_continuous();
        s_rf_suspended = false;
        mesh_set_suspended(false);
        if (s_slot_timer) esp_timer_start_periodic(s_slot_timer, TDMA_SLOT_US);
        ESP_LOGI(TAG, "RF resumed (D-TDMA re-entering LISTEN)");
    }
}

void tdma(void *pvParameters) {
    (void)pvParameters;

    watchdog_register(WDT_BIT_TDMA);
    mesh_init();
    s_tdma_task_hdl = xTaskGetCurrentTaskHandle();

    gpio_config_t g_conf = {
        .intr_type    = GPIO_INTR_POSEDGE,
        .pin_bit_mask = (1ULL << SX_DIO0_NUM),
        .mode         = GPIO_MODE_INPUT,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .pull_up_en   = GPIO_PULLUP_DISABLE
    };
    gpio_config(&g_conf);

    esp_err_t isr_err = gpio_install_isr_service(0);
    if (isr_err == ESP_OK || isr_err == ESP_ERR_INVALID_STATE) {
        gpio_isr_handler_remove(SX_DIO0_NUM);
        gpio_isr_handler_add(SX_DIO0_NUM, gpio_isr_handler, NULL);
    }

    lora_config_t conf = {
        .freq         = SX_DEFAULT_FREQ_MHZ,
        .bw_idx       = SX_DEFAULT_BW_IDX,
        .cr_idx       = SX_DEFAULT_CR_IDX,
        .sf           = SX_DEFAULT_SF,
        .tx_power_dbm = SX_TX_POWER_DBM,
        .crc_on       = true
    };

#if defined(SX_PWR_MOSFET_NUM) && (SX_PWR_MOSFET_NUM >= 0)
    gpio_config_t sx_pwr_conf = {
        .pin_bit_mask = (1ULL << SX_PWR_MOSFET_NUM),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE
    };
    gpio_config(&sx_pwr_conf);
    gpio_set_level(SX_PWR_MOSFET_NUM, SX_PWR_ACTIVE_LEVEL);
    vTaskDelay(pdMS_TO_TICKS(250));
#endif
    while (lora_init(&conf) != 1) {
        ESP_LOGE(TAG, "SX127x initialization failed; retrying in 2s");
        watchdog_report(WDT_BIT_TDMA);
        vTaskDelay(pdMS_TO_TICKS(2000));
    }

    const esp_timer_create_args_t timer_args = {
        .callback = &slot_timer_callback,
        .name     = "tdma_slot"
    };
    esp_timer_create(&timer_args, &s_slot_timer);
    esp_timer_start_periodic(s_slot_timer, TDMA_SLOT_US);

    uint8_t  tx_buf[LORA_MAX_FRAME_LEN];
    uint8_t  rx_buf[256];
    uint32_t notifications = 0;

    lora_start_rx_continuous();
    ESP_LOGI(TAG, "SX127x online (%d MHz, SF%d, %d dBm)",
             SX_DEFAULT_FREQ_MHZ, SX_DEFAULT_SF, SX_TX_POWER_DBM);

    for (;;) {
        BaseType_t got = xTaskNotifyWait(0x00, 0xFFFFFFFFUL, &notifications, pdMS_TO_TICKS(1000));
        watchdog_report(WDT_BIT_TDMA);
        if (got != pdTRUE) continue;

        if (notifications & EVT_RF_CTRL) {
            apply_rf_ctrl_in_task();
        }
        if (s_rf_suspended) {
            continue;
        }

        if (notifications & EVT_DIO0_IRQ) {
            int guard = 5;
            while (guard-- > 0) {
                uint8_t irq = (uint8_t)lora_reg_read(0x12);
                if (irq == 0) break;

                if (irq & IRQ_TX_DONE_MASK) {
                    lora_reg_write(0x12, IRQ_TX_DONE_MASK);
                    s_tx_in_flight = false;
                    diag_inc_counter(DIAG_CNT_SX_TX_OK);
                    lora_start_rx_continuous();
                }

                if (irq & IRQ_RX_DONE_MASK) {
                    int len = lora_receive_packet(rx_buf, sizeof(rx_buf));
                    if (len > 0) {
                        uint32_t resync_slot = 0;
                        int rssi = lora_packet_rssi();
                        float snr = lora_packet_snr();
                        if (mesh_on_rx_frame(rx_buf, len, rssi, snr, &resync_slot)) {
                            s_current_slot = resync_slot;
                            esp_timer_stop(s_slot_timer);
                            esp_timer_start_periodic(s_slot_timer, TDMA_SLOT_US);
                        }
                    } else if (len == -1) {
                        diag_inc_counter(DIAG_CNT_SX_CRC_HW);
                        ESP_LOGW(TAG, "SX127x hardware CRC error");
                    }
                }

                uint8_t rem = (uint8_t)lora_reg_read(0x12);
                if (rem != 0) lora_reg_write(0x12, rem);
                if (gpio_get_level(SX_DIO0_NUM) == 0) break;
            }
        }

        if (notifications & EVT_SLOT_TICK) {
            if (s_tx_in_flight) {
                uint8_t irq = (uint8_t)lora_reg_read(0x12);
                uint8_t op  = (uint8_t)lora_reg_read(0x01);
                if (irq & IRQ_TX_DONE_MASK) {
                    lora_reg_write(0x12, IRQ_TX_DONE_MASK);
                    s_tx_in_flight = false;
                    diag_inc_counter(DIAG_CNT_SX_TX_OK);
                    lora_start_rx_continuous();
                    ESP_LOGW(TAG, "TX_DONE recovered by poll fallback (DIO0=%d, op=0x%02X, irq=0x%02X)",
                             gpio_get_level(SX_DIO0_NUM), op, irq);
                } else {
                    ESP_LOGW(TAG, "TX still in flight (DIO0=%d, op=0x%02X, irq=0x%02X)",
                             gpio_get_level(SX_DIO0_NUM), op, irq);
                    s_tx_in_flight = false;
                    lora_start_rx_continuous();
                }
            }

            if (s_hopping_en && !s_tx_in_flight) {
                uint8_t next_ch = (uint8_t)((s_current_slot / TDMA_MAX_SLOTS) & 3U);
                if (next_ch != s_hop_ch) {
                    s_hop_ch = next_ch;
                    s_hop_count++;
                    lora_set_freq_hz(k_dftdma_freqs_hz[next_ch]);
                    lora_start_rx_continuous();
                }
            }

            int tx_len = 0;
            if (mesh_on_slot_tick(s_current_slot, tx_buf, sizeof(tx_buf), &tx_len) && tx_len > 0) {
                if (lora_send_packet_async(tx_buf, tx_len) < 0) {
                    diag_inc_counter(DIAG_CNT_SX_TX_ERR);
                } else {
                    s_tx_in_flight = true;
                    if (s_tx_debug_left > 0) {
                        s_tx_debug_left--;
                        ESP_LOGI(TAG, "TX_ASYNC len=%d slot=%lu op=0x%02X pa=0x%02X dio0=%d",
                                 tx_len, (unsigned long)(s_current_slot % TDMA_MAX_SLOTS),
                                 (uint8_t)lora_reg_read(0x01),
                                 (uint8_t)lora_reg_read(0x09),
                                 gpio_get_level(SX_DIO0_NUM));
                    }
                }
            } else {
                uint8_t opmode = (uint8_t)lora_reg_read(0x01);
                if (opmode != (0x80 | MODE_RX_CONTINUOUS)) {
                    lora_start_rx_continuous();
                }
            }
            s_current_slot++;
        }
    }
}
