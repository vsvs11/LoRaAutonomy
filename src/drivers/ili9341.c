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
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "config.h"
#include "drivers/ili9341.h"
#include "font5x7.h"

#ifndef DISP_SPI_HOST
#define DISP_SPI_HOST SPI2_HOST
#endif

#define DISP_WIDTH    320
#define DISP_HEIGHT   240

static spi_device_handle_t spi_dev = NULL;

void display_cmd(uint8_t cmd) {
    gpio_set_level(DISP_DC_NUM, 0);
    spi_transaction_t t = {
        .flags   = SPI_TRANS_USE_TXDATA,
        .length  = 8,
        .tx_data = { cmd }
    };
    spi_device_polling_transmit(spi_dev, &t);
}

void display_data_byte(uint8_t data) {
    gpio_set_level(DISP_DC_NUM, 1);
    spi_transaction_t t = {
        .flags   = SPI_TRANS_USE_TXDATA,
        .length  = 8,
        .tx_data = { data }
    };
    spi_device_polling_transmit(spi_dev, &t);
}

void display_data(const void *data, size_t len) {
    if (len == 0 || data == NULL) return;
    gpio_set_level(DISP_DC_NUM, 1);
    spi_transaction_t t_data = {
        .length    = len * 8,
        .tx_buffer = data
    };
    spi_device_transmit(spi_dev, &t_data);
}

void display_init(void) {
#if (DISP_DC_NUM < 0) || (DISP_RESET_NUM < 0) || (DISP_CS_NUM < 0)
    return;
#else
    gpio_config_t gpio_conf = {
        .pin_bit_mask = (1ULL << DISP_DC_NUM) | (1ULL << DISP_RESET_NUM),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE
    };
    gpio_config(&gpio_conf);
    gpio_set_level(DISP_DC_NUM, 0);

    /* Hardware reset pulse */
    gpio_set_level(DISP_RESET_NUM, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(DISP_RESET_NUM, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    if (spi_dev == NULL) {
        spi_bus_config_t buscfg = {
            .mosi_io_num     = DISP_MOSI_NUM,
            .miso_io_num     = -1,
            .sclk_io_num     = DISP_SCLK_NUM,
            .quadwp_io_num   = -1,
            .quadhd_io_num   = -1,
            .max_transfer_sz = DISP_MAX_TRANSFER_SZ
        };
        esp_err_t err = spi_bus_initialize(DISP_SPI_HOST, &buscfg, SPI_DMA_CH_AUTO);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            return;
        }

        spi_device_interface_config_t devcfg = {
            .clock_speed_hz = DISP_FREQ,
            .mode           = 0,
            .spics_io_num   = DISP_CS_NUM,
            .queue_size     = 7
        };
        if (spi_bus_add_device(DISP_SPI_HOST, &devcfg, &spi_dev) != ESP_OK) {
            return;
        }
    }

    display_cmd(0x11); /* Sleep Out */
    vTaskDelay(pdMS_TO_TICKS(120));
    display_cmd(0x36); /* MADCTL: landscape + BGR */
    display_data_byte(0x28);
    display_cmd(0x3A); /* COLMOD: 16-bit RGB565 */
    display_data_byte(0x55);
    display_cmd(0x29); /* Display ON */
    vTaskDelay(pdMS_TO_TICKS(20));
#endif
}

void display_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
    uint8_t caset[4] = { (uint8_t)(x0 >> 8), (uint8_t)(x0 & 0xFF),
                         (uint8_t)(x1 >> 8), (uint8_t)(x1 & 0xFF) };
    uint8_t raset[4] = { (uint8_t)(y0 >> 8), (uint8_t)(y0 & 0xFF),
                         (uint8_t)(y1 >> 8), (uint8_t)(y1 & 0xFF) };

    display_cmd(0x2A);
    display_data(caset, 4);
    display_cmd(0x2B);
    display_data(raset, 4);
    display_cmd(0x2C);
}

void display_fill_screen(uint16_t color) {
    display_set_window(0, 0, DISP_WIDTH - 1, DISP_HEIGHT - 1);

    const size_t chunk_pixels = DISP_WIDTH * 20;
    const size_t chunk_bytes  = chunk_pixels * sizeof(uint16_t);

    uint16_t *line_buf = (uint16_t *)heap_caps_malloc(chunk_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!line_buf) return;

    uint16_t swapped = (uint16_t)((color >> 8) | (color << 8));
    for (size_t i = 0; i < chunk_pixels; i++) line_buf[i] = swapped;
    for (int i = 0; i < (DISP_HEIGHT / 20); i++) display_data(line_buf, chunk_bytes);
    free(line_buf);
}

void display_fill_rect(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint16_t color) {
    if (x0 > x1 || y0 > y1 || x0 >= DISP_WIDTH || y0 >= DISP_HEIGHT) return;
    if (x1 >= DISP_WIDTH)  x1 = DISP_WIDTH - 1;
    if (y1 >= DISP_HEIGHT) y1 = DISP_HEIGHT - 1;

    display_set_window(x0, y0, x1, y1);
    size_t total_pixels = (size_t)(x1 - x0 + 1) * (size_t)(y1 - y0 + 1);

    #define CHUNK_PIXELS 64
    static DMA_ATTR uint16_t chunk[CHUNK_PIXELS];

    uint16_t swapped = (uint16_t)((color >> 8) | (color << 8));
    for (size_t i = 0; i < CHUNK_PIXELS; i++) chunk[i] = swapped;

    while (total_pixels > 0) {
        size_t to_send = (total_pixels > CHUNK_PIXELS) ? CHUNK_PIXELS : total_pixels;
        display_data(chunk, to_send * sizeof(uint16_t));
        total_pixels -= to_send;
    }
}

static void draw_hline_clamped(int16_t x0, int16_t x1, int16_t y, uint16_t color) {
    if (y < 0 || y >= DISP_HEIGHT) return;
    if (x0 > x1) { int16_t t = x0; x0 = x1; x1 = t; }
    if (x1 < 0 || x0 >= DISP_WIDTH) return;
    if (x0 < 0) x0 = 0;
    if (x1 >= DISP_WIDTH) x1 = DISP_WIDTH - 1;
    display_fill_rect((uint16_t)x0, (uint16_t)y, (uint16_t)x1, (uint16_t)y, color);
}

void display_fill_circle(int16_t x0, int16_t y0, int16_t r, uint16_t color) {
    if (r < 0) return;
    int16_t x = 0;
    int16_t y = r;
    int16_t d = 3 - 2 * r;

    while (y >= x) {
        draw_hline_clamped(x0 - x, x0 + x, y0 + y, color);
        draw_hline_clamped(x0 - x, x0 + x, y0 - y, color);
        draw_hline_clamped(x0 - y, x0 + y, y0 + x, color);
        draw_hline_clamped(x0 - y, x0 + y, y0 - x, color);

        if (d < 0) d += 4 * x + 6;
        else { d += 4 * (x - y) + 10; y--; }
        x++;
    }
}

void display_draw_line(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color) {
    if (y0 == y1) { draw_hline_clamped(x0, x1, y0, color); return; }
    if (x0 == x1) {
        if (x0 < 0 || x0 >= DISP_WIDTH) return;
        if (y0 > y1) { int16_t t = y0; y0 = y1; y1 = t; }
        if (y1 < 0 || y0 >= DISP_HEIGHT) return;
        if (y0 < 0) y0 = 0;
        if (y1 >= DISP_HEIGHT) y1 = DISP_HEIGHT - 1;
        display_fill_rect((uint16_t)x0, (uint16_t)y0, (uint16_t)x0, (uint16_t)y1, color);
        return;
    }

    int16_t dx = abs(x1 - x0);
    int16_t sx = (x0 < x1) ? 1 : -1;
    int16_t dy = -abs(y1 - y0);
    int16_t sy = (y0 < y1) ? 1 : -1;
    int16_t err = dx + dy;

    for (;;) {
        if (x0 >= 0 && x0 < DISP_WIDTH && y0 >= 0 && y0 < DISP_HEIGHT) {
            display_fill_rect((uint16_t)x0, (uint16_t)y0, (uint16_t)x0, (uint16_t)y0, color);
        }
        if (x0 == x1 && y0 == y1) break;
        int16_t e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void display_draw_char(int16_t x, int16_t y, char c, uint16_t color, uint16_t bg, uint8_t size) {
    if (size == 0) return;
    const uint8_t *bitmap = &font[(uint8_t)c * 5];

    for (int8_t i = 0; i < 5; i++) {
        uint8_t line = bitmap[i];
        for (int8_t j = 0; j < 8; j++) {
            uint16_t px_color = (line & 0x01) ? color : bg;
            if ((line & 0x01) || (bg != color)) {
                int16_t px = x + i * size;
                int16_t py = y + j * size;
                if (px >= 0 && py >= 0 && px < DISP_WIDTH && py < DISP_HEIGHT) {
                    display_fill_rect((uint16_t)px, (uint16_t)py,
                                      (uint16_t)(px + size - 1), (uint16_t)(py + size - 1), px_color);
                }
            }
            line >>= 1;
        }
    }

    if (bg != color) {
        int16_t px = x + 5 * size;
        if (px >= 0 && y >= 0 && px < DISP_WIDTH && y < DISP_HEIGHT) {
            display_fill_rect((uint16_t)px, (uint16_t)y,
                              (uint16_t)(px + size - 1), (uint16_t)(y + 8 * size - 1), bg);
        }
    }
}

void display_draw_string(int16_t x, int16_t y, const char *str, uint16_t color, uint16_t bg, uint8_t size) {
    if (!str || size == 0) return;
    int16_t cursor_x = x;
    int16_t cursor_y = y;

    while (*str) {
        if (*str == '\n') {
            cursor_y += 8 * size + 2;
            cursor_x = x;
        } else {
            display_draw_char(cursor_x, cursor_y, *str, color, bg, size);
            cursor_x += 6 * size;
        }
        str++;
    }
}
