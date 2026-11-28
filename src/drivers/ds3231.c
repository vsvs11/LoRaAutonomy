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
#include "config.h"
#include "drivers/i2c_bus.h"
#include "drivers/ds3231.h"

#define REG_SECONDS                    0x00
#define REG_MINUTES                    0x01
#define REG_HOURS                      0x02
#define REG_DAY                        0x03
#define REG_DATE                       0x04
#define REG_MONTH                      0x05
#define REG_YEAR                       0x06
#define REG_CONTROL                    0x0E
#define REG_STATUS                     0x0F
#define REG_TEMP_MSB                   0x11
#define REG_TEMP_LSB                   0x12

#define CTRL_EOSC                      (1 << 7)
#define CTRL_BBSQW                     (1 << 6)
#define CTRL_RS2                       (1 << 4)
#define CTRL_RS1                       (1 << 3)
#define CTRL_INTCN                     (1 << 2)

#define STAT_OSF                       (1 << 7)
#define STAT_EN32KHZ                   (1 << 3)
#define STAT_A2F                       (1 << 1)
#define STAT_A1F                       (1 << 0)

#define DS3231_ADDR                    0x68

static uint8_t dec_to_bcd(uint8_t val) {
    return (uint8_t)(((val / 10) << 4) | (val % 10));
}

static uint8_t bcd_to_dec(uint8_t val) {
    return (uint8_t)(((val >> 4) * 10) + (val & 0x0F));
}

int ds3231_reg_write(uint8_t reg, uint8_t data) {
    return (i2c_bus_write(DS3231_ADDR, reg, &data, 1) == 0) ? 1 : -1;
}

int ds3231_reg_read(uint8_t reg) {
    uint8_t data = 0;
    if (i2c_bus_read(DS3231_ADDR, reg, &data, 1) == 0) {
        return data;
    }
    return -1;
}

int ds3231_init(ds3231_config_t *config) {
    if (i2c_bus_init() != 0) {
        return -1;
    }

    int status = ds3231_reg_read(REG_STATUS);
    if (status == -1) return -1;

    int ctrl = ds3231_reg_read(REG_CONTROL);
    if (ctrl == -1) return -1;

    /* Enable internal oscillator */
    ctrl &= ~CTRL_EOSC;

    if (config != NULL) {
        ctrl &= ~(CTRL_RS1 | CTRL_RS2);
        ctrl |= ((config->sqw_rate & 0x03) << 3);
        if (config->enable_sqw) ctrl &= ~CTRL_INTCN;
        else                    ctrl |= CTRL_INTCN;

        if (config->enable_32khz) status |= STAT_EN32KHZ;
        else                      status &= ~STAT_EN32KHZ;
    } else {
        ctrl   |= CTRL_INTCN;
        status &= ~STAT_EN32KHZ;
    }

    ds3231_reg_write(REG_CONTROL, (uint8_t)ctrl);
    ds3231_reg_write(REG_STATUS, (uint8_t)status);
    return 1;
}

int ds3231_set_time(const ds3231_time_t *time) {
    if (time == NULL) return -1;

    uint8_t raw[7];
    raw[0] = dec_to_bcd(time->seconds % 60);
    raw[1] = dec_to_bcd(time->minutes % 60);
    raw[2] = dec_to_bcd(time->hours % 24);
    raw[3] = dec_to_bcd((time->day >= 1 && time->day <= 7) ? time->day : 1);
    raw[4] = dec_to_bcd((time->date >= 1 && time->date <= 31) ? time->date : 1);

    uint8_t century = (time->year >= 2000) ? 0x80 : 0x00;
    uint8_t yr = (time->year >= 2000) ? (uint8_t)(time->year - 2000) : (uint8_t)(time->year % 100);
    raw[5] = dec_to_bcd((time->month >= 1 && time->month <= 12) ? time->month : 1) | century;
    raw[6] = dec_to_bcd(yr);

    if (i2c_bus_write(DS3231_ADDR, REG_SECONDS, raw, sizeof(raw)) != 0) {
        return -1;
    }

    /* Clear Oscillator Stop Flag (OSF) after valid time update */
    int status = ds3231_reg_read(REG_STATUS);
    if (status != -1) {
        ds3231_reg_write(REG_STATUS, (uint8_t)(status & ~STAT_OSF));
    }
    return 1;
}

int ds3231_get_time(ds3231_time_t *time) {
    if (time == NULL) return -1;

    uint8_t raw[7] = {0};
    if (i2c_bus_read(DS3231_ADDR, REG_SECONDS, raw, sizeof(raw)) != 0) {
        return -1;
    }

    time->seconds = bcd_to_dec(raw[0] & 0x7F);
    time->minutes = bcd_to_dec(raw[1] & 0x7F);

    if (raw[2] & 0x40) {
        uint8_t hr = bcd_to_dec(raw[2] & 0x1F);
        bool pm = (raw[2] & 0x20) != 0;
        if (hr == 12) hr = 0;
        time->hours = pm ? (hr + 12) : hr;
    } else {
        time->hours = bcd_to_dec(raw[2] & 0x3F);
    }

    time->day   = bcd_to_dec(raw[3] & 0x07);
    time->date  = bcd_to_dec(raw[4] & 0x3F);
    time->month = bcd_to_dec(raw[5] & 0x1F);
    time->year  = 2000 + bcd_to_dec(raw[6]);
    return 1;
}

float ds3231_temperature(void) {
    uint8_t raw[2] = {0};
    if (i2c_bus_read(DS3231_ADDR, REG_TEMP_MSB, raw, 2) != 0) {
        return 0.0f;
    }
    int8_t msb = (int8_t)raw[0];
    uint8_t frac = (raw[1] >> 6) & 0x03;
    return (float)msb + ((float)frac * 0.25f);
}

bool ds3231_lost_power(void) {
    int status = ds3231_reg_read(REG_STATUS);
    if (status == -1) return true;
    return (status & STAT_OSF) != 0;
}

void ds3231_clear_alarm_flags(void) {
    int status = ds3231_reg_read(REG_STATUS);
    if (status != -1) {
        ds3231_reg_write(REG_STATUS, (uint8_t)(status & ~(STAT_A1F | STAT_A2F)));
    }
}

void ds3231_sleep(void) {
    int status = ds3231_reg_read(REG_STATUS);
    if (status != -1) {
        ds3231_reg_write(REG_STATUS, (uint8_t)(status & ~STAT_EN32KHZ));
    }
    int ctrl = ds3231_reg_read(REG_CONTROL);
    if (ctrl != -1) {
        ds3231_reg_write(REG_CONTROL, (uint8_t)((ctrl | CTRL_INTCN) & ~CTRL_BBSQW));
    }
}

void ds3231_wakeup(void) {
    int ctrl = ds3231_reg_read(REG_CONTROL);
    if (ctrl != -1) {
        ds3231_reg_write(REG_CONTROL, (uint8_t)(ctrl & ~CTRL_EOSC));
    }
}

void ds3231_close(void) {
    /* Preserve shared I2C0 bus for BQ27441-G1 */
    ds3231_sleep();
}
