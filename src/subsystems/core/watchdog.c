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

#include "subsystems/core/watchdog.h"
#include "subsystems/core/diag.h"
#include "config.h"
#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "esp_log.h"

static const char *TAG = "core_wdt";

static EventGroupHandle_t s_watchdog_group = NULL;
static portMUX_TYPE       s_wdt_lock       = portMUX_INITIALIZER_UNLOCKED;
static EventBits_t        s_watched_mask   = 0;
static int64_t            s_last_seen_ms[8]= {0};

static void tpl5010_feed(void) {
#if defined(WDT_TPL_DONE_NUM) && (WDT_TPL_DONE_NUM >= 0)
    gpio_set_level(WDT_TPL_DONE_NUM, 1);
    esp_rom_delay_us(50);
    gpio_set_level(WDT_TPL_DONE_NUM, 0);
#endif
}

int watchdog_init(void) {
#if defined(WDT_TPL_DONE_NUM) && (WDT_TPL_DONE_NUM >= 0)
    gpio_config_t conf = {
        .pin_bit_mask = (1ULL << WDT_TPL_DONE_NUM),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE
    };
    gpio_config(&conf);
    gpio_set_level(WDT_TPL_DONE_NUM, 0);
#endif

    if (s_watchdog_group == NULL) {
        s_watchdog_group = xEventGroupCreate();
        if (s_watchdog_group == NULL) {
            ESP_LOGE(TAG, "Failed to create watchdog event group");
            return -1;
        }
    }
    return 0;
}

void watchdog_register(EventBits_t task_bit) {
    int64_t now = esp_timer_get_time() / 1000LL;
    portENTER_CRITICAL(&s_wdt_lock);
    s_watched_mask |= task_bit;
    for (int i = 0; i < 8; i++) {
        if (task_bit & (1UL << i)) s_last_seen_ms[i] = now;
    }
    portEXIT_CRITICAL(&s_wdt_lock);
}

void watchdog_unregister(EventBits_t task_bit) {
    portENTER_CRITICAL(&s_wdt_lock);
    s_watched_mask &= ~task_bit;
    portEXIT_CRITICAL(&s_wdt_lock);
    if (s_watchdog_group != NULL) {
        xEventGroupClearBits(s_watchdog_group, task_bit);
    }
}

void watchdog_report(EventBits_t task_bit) {
    int64_t now = esp_timer_get_time() / 1000LL;
    portENTER_CRITICAL(&s_wdt_lock);
    for (int i = 0; i < 8; i++) {
        if (task_bit & (1UL << i)) s_last_seen_ms[i] = now;
    }
    portEXIT_CRITICAL(&s_wdt_lock);

    if (s_watchdog_group != NULL) {
        xEventGroupSetBits(s_watchdog_group, task_bit);
    }
}

EventBits_t watchdog_get_mask(void) {
    portENTER_CRITICAL(&s_wdt_lock);
    EventBits_t m = s_watched_mask;
    portEXIT_CRITICAL(&s_wdt_lock);
    return m;
}

uint32_t watchdog_get_age_ms(uint8_t bit_index) {
    if (bit_index >= 8) return 0;
    int64_t now = esp_timer_get_time() / 1000LL;
    portENTER_CRITICAL(&s_wdt_lock);
    int64_t ts = s_last_seen_ms[bit_index];
    portEXIT_CRITICAL(&s_wdt_lock);
    if (ts <= 0 || now < ts) return 0;
    return (uint32_t)(now - ts);
}

void watchdog(void *pvParameters) {
    (void)pvParameters;

    if (watchdog_init() != 0) {
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Watchdog supervisor online (timeout=%d ms)", HEARTBEAT_TIMEOUT_MS);

    for (;;) {
        portENTER_CRITICAL(&s_wdt_lock);
        EventBits_t expected = s_watched_mask;
        portEXIT_CRITICAL(&s_wdt_lock);

        if (expected == 0) {
            tpl5010_feed();
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        EventBits_t received = xEventGroupWaitBits(
            s_watchdog_group,
            expected,
            pdTRUE,
            pdTRUE,
            pdMS_TO_TICKS(HEARTBEAT_TIMEOUT_MS)
        );

        EventBits_t missing = expected & ~received;
        if (missing == 0) {
            /* All registered subsystems reported alive; strobe external TPL5010 */
            tpl5010_feed();
        } else {
            diag_inc_counter(DIAG_CNT_WDT_TIMEOUT);
            diag_event_push("wdt", "Heartbeat timeout missing=0x%02lx", (unsigned long)missing);
            ESP_LOGW(TAG, "Heartbeat timeout! Missing mask=0x%02lx (CORE=1 TDMA=2 ECO=4 HARD=8)",
                     (unsigned long)missing);
        }
    }
}
