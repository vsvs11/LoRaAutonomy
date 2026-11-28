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

#include "drivers/i2c_bus.h"
#include "subsystems/core/diag.h"
#include "config.h"
#include "driver/i2c.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "i2c_bus";

static SemaphoreHandle_t s_i2c_mutex   = NULL;
static bool              s_i2c_ready   = false;
static uint32_t          s_i2c_err_cnt = 0;

int i2c_bus_init(void) {
    if (s_i2c_ready) {
        return 0;
    }

    if (s_i2c_mutex == NULL) {
        s_i2c_mutex = xSemaphoreCreateMutex();
        if (s_i2c_mutex == NULL) {
            return -1;
        }
    }

    i2c_config_t conf = {
        .mode             = I2C_MODE_MASTER,
        .sda_io_num       = I2C_SDA_NUM,
        .scl_io_num       = I2C_SCL_NUM,
        .sda_pullup_en    = GPIO_PULLUP_ENABLE,
        .scl_pullup_en    = GPIO_PULLUP_ENABLE,
        .master.clk_speed = I2C_FREQ_HZ,
    };

    esp_err_t err = i2c_param_config(I2C_BUS_PORT, &conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_param_config failed: %d", err);
        return -1;
    }

    err = i2c_driver_install(I2C_BUS_PORT, conf.mode, 0, 0, 0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "i2c_driver_install failed: %d", err);
        return -1;
    }

    s_i2c_ready = true;
    return 0;
}

void i2c_bus_lock(void) {
    if (s_i2c_mutex != NULL) {
        xSemaphoreTake(s_i2c_mutex, portMAX_DELAY);
    }
}

void i2c_bus_unlock(void) {
    if (s_i2c_mutex != NULL) {
        xSemaphoreGive(s_i2c_mutex);
    }
}

bool i2c_bus_probe(uint8_t addr) {
    if (!s_i2c_ready) return false;

    i2c_bus_lock();
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (uint8_t)((addr << 1) | I2C_MASTER_WRITE), true);
    i2c_master_stop(cmd);
    esp_err_t err = i2c_master_cmd_begin(I2C_BUS_PORT, cmd, pdMS_TO_TICKS(50));
    i2c_cmd_link_delete(cmd);
    i2c_bus_unlock();

    return (err == ESP_OK);
}

int i2c_bus_write(uint8_t addr, uint8_t reg, const uint8_t *data, size_t len) {
    if (!s_i2c_ready || len > 64) {
        return -1;
    }
    uint8_t buf[65];
    buf[0] = reg;
    if (len > 0 && data != NULL) {
        memcpy(&buf[1], data, len);
    }

    i2c_bus_lock();
    esp_err_t err = i2c_master_write_to_device(
        I2C_BUS_PORT, addr, buf, len + 1, pdMS_TO_TICKS(100)
    );
    if (err != ESP_OK) {
        s_i2c_err_cnt++;
        diag_inc_counter(DIAG_CNT_I2C_ERR);
    }
    i2c_bus_unlock();
    return (err == ESP_OK) ? 0 : -1;
}

int i2c_bus_read(uint8_t addr, uint8_t reg, uint8_t *data, size_t len) {
    if (!s_i2c_ready || data == NULL || len == 0) {
        return -1;
    }

    i2c_bus_lock();
    esp_err_t err = i2c_master_write_read_device(
        I2C_BUS_PORT, addr, &reg, 1, data, len, pdMS_TO_TICKS(100)
    );
    if (err != ESP_OK) {
        s_i2c_err_cnt++;
        diag_inc_counter(DIAG_CNT_I2C_ERR);
    }
    i2c_bus_unlock();
    return (err == ESP_OK) ? 0 : -1;
}

uint32_t i2c_bus_get_err_count(void) {
    return s_i2c_err_cnt;
}
