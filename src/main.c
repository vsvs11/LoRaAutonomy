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

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "config.h"
#include "kernel.h"
#include "drivers/i2c_bus.h"
#include "subsystems/core/diag.h"
#include "subsystems/core/watchdog.h"
#include "subsystems/core/cli.h"
#include "subsystems/hard/hard.h"
#include "subsystems/eco/eco.h"
#include "subsystems/lora_tdma/tdma.h"
#include "subsystems/lora_ota/lora_ota.h"
#include "subsystems/net/wifi_cli.h"

static const char *TAG = "boot";

static void core_heartbeat_task(void *pvParameters) {
    (void)pvParameters;
    uint32_t uptime_sec = 0;

    watchdog_register(WDT_BIT_CORE);

    for (;;) {
        watchdog_report(WDT_BIT_CORE);
        if ((uptime_sec % 30) == 0 && uptime_sec > 0) {
            ESP_LOGI(TAG, "Core OK | %s v%s | uptime=%lu s | heap=%lu B",
                     BOARD_NAME, LORA_AUTONOMY_VERSION,
                     (unsigned long)uptime_sec,
                     (unsigned long)esp_get_free_heap_size());
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
        uptime_sec++;
    }
}

void app_main(void) {
    /* Clamp high-current peripheral MOSFETs OFF immediately before any bus init */
    hard_early_clamp_rails();

    diag_init();

    ESP_LOGI(TAG, "==============================================");
    ESP_LOGI(TAG, "  LoRaAutonomy Firmware v%s", LORA_AUTONOMY_VERSION);
    ESP_LOGI(TAG, "  Target Board : %s", BOARD_NAME);
    ESP_LOGI(TAG, "  Reset Reason : %s", diag_reset_reason_str());
    ESP_LOGI(TAG, "==============================================");

    if (kernel_init() != KERNEL_STATUS_OK) {
        ESP_LOGE(TAG, "Kernel initialization failed");
        return;
    }

    if (watchdog_init() != 0) {
        ESP_LOGE(TAG, "Watchdog initialization failed");
        return;
    }

    i2c_bus_init();

    /* Staggered subsystem launch prevents 3.3V LDO inrush brownouts */
    create_task("watchdog", watchdog,            NULL, 3072, 12, NULL, SUBSYS_CORE);
    create_task("core_hb",  core_heartbeat_task, NULL, 2048,  5, NULL, SUBSYS_CORE);

    vTaskDelay(pdMS_TO_TICKS(BOOT_STAGGER_MS));
    create_task("hard",     hard_task,           NULL, 4096,  8, NULL, SUBSYS_HARD);

    vTaskDelay(pdMS_TO_TICKS(BOOT_STAGGER_MS));
    create_task("eco",      eco_task,            NULL, 4096,  9, NULL, SUBSYS_ECO);

    vTaskDelay(pdMS_TO_TICKS(BOOT_STAGGER_MS));
    create_task("tdma",     tdma,                NULL, 4096, 10, NULL, SUBSYS_TDMA);

    vTaskDelay(pdMS_TO_TICKS(200));
    create_task("cli",      cli_task,            NULL, CLI_TASK_STACK, 4, NULL, SUBSYS_CORE);

    /* Confirm running OTA image valid after all subsystems start cleanly */
    vTaskDelay(pdMS_TO_TICKS(500));
    lora_ota_confirm_running();

#if defined(WIFI_AUTOSTART) && (WIFI_AUTOSTART)
    /* Start Wi-Fi STA + TCP remote CLI (:2323) after LoRa rail stabilizes */
    vTaskDelay(pdMS_TO_TICKS(3500));
    wifi_cli_autostart();
#endif
}
