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

#include "bq27441_g1.h"
#include <string.h>

/* Standard Commands */
#define REG_CONTROL                             0x00U
#define REG_TEMPERATURE                         0x02U
#define REG_VOLTAGE                             0x04U
#define REG_FLAGS                               0x06U
#define REG_NOMINAL_AVAILABLE_CAPACITY          0x08U
#define REG_FULL_AVAILABLE_CAPACITY             0x0AU
#define REG_REMAINING_CAPACITY                  0x0CU
#define REG_FULL_CHARGE_CAPACITY                0x0EU
#define REG_AVERAGE_CURRENT                     0x10U
#define REG_STANDBY_CURRENT                     0x12U
#define REG_MAX_LOAD_CURRENT                    0x14U
#define REG_AVERAGE_POWER                       0x18U
#define REG_STATE_OF_CHARGE                     0x1CU
#define REG_INTERNAL_TEMPERATURE                0x1EU
#define REG_STATE_OF_HEALTH                     0x20U
#define REG_STATE_OF_CHARGE_UNFILTERED          0x30U

/* Extended Data Commands */
#define REG_DATA_CLASS                          0x3EU
#define REG_DATA_BLOCK                          0x3FU
#define REG_BLOCK_DATA                          0x40U
#define REG_BLOCK_DATA_CHECKSUM                 0x60U
#define REG_BLOCK_DATA_CONTROL                  0x61U

/* Control Subcommands */
#define CTRL_CONTROL_STATUS                     0x0000U
#define CTRL_DEVICE_TYPE                        0x0001U
#define CTRL_SET_HIBERNATE                      0x0011U
#define CTRL_CLEAR_HIBERNATE                    0x0012U
#define CTRL_SET_CFGUPDATE                      0x0013U
#define CTRL_SEALED                             0x0020U
#define CTRL_SOFT_RESET                         0x0042U
#define CTRL_EXIT_CFGUPDATE                     0x0043U
#define CTRL_UNSEAL_KEY                         0x8000U

/* Control Status Bits */
#define STATUS_SS_BIT                           (1U << 13)

/* Extended Data Subclasses */
#define SUBCLASS_STATE                          0x52U
#define SUBCLASS_RA_RAM                         0x59U

/* Offsets in Subclass 0x52 Block 0 */
#define OFFSET_DESIGN_CAPACITY                  10U
#define OFFSET_DESIGN_ENERGY                    12U
#define OFFSET_TERMINATE_VOLTAGE                16U
#define OFFSET_TAPER_RATE                       27U

/* Default Battery Fallback Parameters */
#define DEFAULT_DESIGN_CAP_MAH                  2000U
#define DEFAULT_DESIGN_ENERGY_MWH               7400U
#define DEFAULT_TERM_VOLTAGE_MV                 3200U
#define DEFAULT_TAPER_CURRENT_MA                100U

/* Timing Constants (ms) */
#define BQ_CMD_DELAY_MS                         2U
#define BQ_BLOCK_SETTLE_MS                      5U
#define BQ_CHECKSUM_WRITE_DELAY_MS              10U
#define BQ_CFGUPDATE_POLL_MS                    10U
#define BQ_CFGUPDATE_MAX_RETRIES                120U

static inline void bq_lock(bq27441_dev_t *dev) {
    if (dev->hal.lock != NULL) dev->hal.lock(dev->hal.user_ctx);
}

static inline void bq_unlock(bq27441_dev_t *dev) {
    if (dev->hal.unlock != NULL) dev->hal.unlock(dev->hal.user_ctx);
}

static inline void bq_delay(bq27441_dev_t *dev, uint32_t ms) {
    dev->hal.delay_ms(ms, dev->hal.user_ctx);
}

static bq27441_status_t bq_write_bytes(bq27441_dev_t *dev, uint8_t reg, const uint8_t *data, size_t len) {
    int res = dev->hal.i2c_write(dev->i2c_addr, reg, data, len, dev->hal.user_ctx);
    return (res == 0) ? BQ27441_OK : BQ27441_ERR_I2C;
}

static bq27441_status_t bq_read_bytes(bq27441_dev_t *dev, uint8_t reg, uint8_t *data, size_t len) {
    int res = dev->hal.i2c_read(dev->i2c_addr, reg, data, len, dev->hal.user_ctx);
    return (res == 0) ? BQ27441_OK : BQ27441_ERR_I2C;
}

static bq27441_status_t bq_read_word(bq27441_dev_t *dev, uint8_t reg, uint16_t *val) {
    uint8_t buf[2] = {0};
    bq27441_status_t st = bq_read_bytes(dev, reg, buf, 2U);
    if (st == BQ27441_OK) {
        *val = (uint16_t)(((uint16_t)buf[1] << 8) | buf[0]);
    }
    return st;
}

static bq27441_status_t bq_write_word(bq27441_dev_t *dev, uint8_t reg, uint16_t val) {
    uint8_t buf[2] = { (uint8_t)(val & 0xFFU), (uint8_t)((val >> 8) & 0xFFU) };
    return bq_write_bytes(dev, reg, buf, 2U);
}

static bq27441_status_t bq_ctrl_write(bq27441_dev_t *dev, uint16_t subcmd) {
    bq27441_status_t st = bq_write_word(dev, REG_CONTROL, subcmd);
    bq_delay(dev, BQ_CMD_DELAY_MS);
    return st;
}

static bq27441_status_t bq_ctrl_read(bq27441_dev_t *dev, uint16_t subcmd, uint16_t *val) {
    bq27441_status_t st = bq_ctrl_write(dev, subcmd);
    if (st != BQ27441_OK) return st;
    return bq_read_word(dev, REG_CONTROL, val);
}

static uint32_t bq_calc_crc32(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFUL;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint32_t)p[i];
        for (uint8_t bit = 0; bit < 8U; bit++) {
            crc = ((crc & 1UL) != 0UL) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
        }
    }
    return ~crc;
}

static uint8_t bq_calc_block_checksum(const uint8_t *block) {
    uint8_t sum = 0;
    for (size_t i = 0; i < BQ27441_BLOCK_SIZE; i++) {
        sum = (uint8_t)(sum + block[i]);
    }
    return (uint8_t)(0xFFU - sum);
}

static bq27441_status_t bq_is_sealed(bq27441_dev_t *dev, bool *sealed) {
    uint16_t status = 0;
    bq27441_status_t st = bq_ctrl_read(dev, CTRL_CONTROL_STATUS, &status);
    if (st == BQ27441_OK) *sealed = ((status & STATUS_SS_BIT) != 0U);
    return st;
}

static bq27441_status_t bq_unseal(bq27441_dev_t *dev) {
    bq27441_status_t st = bq_ctrl_write(dev, CTRL_UNSEAL_KEY);
    if (st != BQ27441_OK) return st;
    st = bq_ctrl_write(dev, CTRL_UNSEAL_KEY);
    if (st != BQ27441_OK) return st;
    bq_delay(dev, BQ_BLOCK_SETTLE_MS);
    return BQ27441_OK;
}

static bq27441_status_t bq_seal(bq27441_dev_t *dev) {
    bq27441_status_t st = bq_ctrl_write(dev, CTRL_SEALED);
    bq_delay(dev, BQ_BLOCK_SETTLE_MS);
    return st;
}

static bq27441_status_t bq_enter_cfgupdate(bq27441_dev_t *dev) {
    bq27441_status_t st = bq_unseal(dev);
    if (st != BQ27441_OK) return st;

    uint16_t flags = 0;
    if (bq_read_word(dev, REG_FLAGS, &flags) == BQ27441_OK && (flags & BQ27441_FLAG_CFGUPMODE)) {
        return BQ27441_OK;
    }

    st = bq_ctrl_write(dev, CTRL_SET_CFGUPDATE);
    if (st != BQ27441_OK) return st;

    for (uint32_t i = 0; i < BQ_CFGUPDATE_MAX_RETRIES; i++) {
        if (bq_read_word(dev, REG_FLAGS, &flags) == BQ27441_OK && (flags & BQ27441_FLAG_CFGUPMODE)) {
            return BQ27441_OK;
        }
        bq_delay(dev, BQ_CFGUPDATE_POLL_MS);
    }
    return BQ27441_ERR_TIMEOUT;
}

static bq27441_status_t bq_exit_cfgupdate(bq27441_dev_t *dev, bool run_resim, bool restore_seal) {
    uint16_t cmd = run_resim ? CTRL_SOFT_RESET : CTRL_EXIT_CFGUPDATE;
    bq27441_status_t st = bq_ctrl_write(dev, cmd);
    if (st != BQ27441_OK) return st;

    uint16_t flags = 0;
    for (uint32_t i = 0; i < BQ_CFGUPDATE_MAX_RETRIES; i++) {
        if (bq_read_word(dev, REG_FLAGS, &flags) == BQ27441_OK && ((flags & BQ27441_FLAG_CFGUPMODE) == 0U)) {
            if (restore_seal) (void)bq_seal(dev);
            return BQ27441_OK;
        }
        bq_delay(dev, BQ_CFGUPDATE_POLL_MS);
    }
    return BQ27441_ERR_TIMEOUT;
}

static bq27441_status_t bq_select_block(bq27441_dev_t *dev, uint8_t subclass, uint8_t block_idx) {
    uint8_t zero = 0x00U;
    bq27441_status_t st = bq_write_bytes(dev, REG_BLOCK_DATA_CONTROL, &zero, 1U);
    if (st != BQ27441_OK) return st;
    bq_delay(dev, BQ_CMD_DELAY_MS);

    st = bq_write_bytes(dev, REG_DATA_CLASS, &subclass, 1U);
    if (st != BQ27441_OK) return st;
    bq_delay(dev, BQ_CMD_DELAY_MS);

    st = bq_write_bytes(dev, REG_DATA_BLOCK, &block_idx, 1U);
    if (st != BQ27441_OK) return st;
    bq_delay(dev, BQ_BLOCK_SETTLE_MS);
    return BQ27441_OK;
}

static bq27441_status_t bq_read_block(bq27441_dev_t *dev, uint8_t subclass, uint8_t block_idx, uint8_t *out_buf) {
    bq27441_status_t st = bq_select_block(dev, subclass, block_idx);
    if (st != BQ27441_OK) return st;

    st = bq_read_bytes(dev, REG_BLOCK_DATA, out_buf, BQ27441_BLOCK_SIZE);
    if (st != BQ27441_OK) return st;

    uint8_t chip_csum = 0;
    st = bq_read_bytes(dev, REG_BLOCK_DATA_CHECKSUM, &chip_csum, 1U);
    if (st != BQ27441_OK) return st;

    if (chip_csum != bq_calc_block_checksum(out_buf)) return BQ27441_ERR_CHECKSUM;
    return BQ27441_OK;
}

static bq27441_status_t bq_write_block(bq27441_dev_t *dev, uint8_t subclass, uint8_t block_idx, const uint8_t *in_buf) {
    bq27441_status_t st = bq_select_block(dev, subclass, block_idx);
    if (st != BQ27441_OK) return st;

    st = bq_write_bytes(dev, REG_BLOCK_DATA, in_buf, BQ27441_BLOCK_SIZE);
    if (st != BQ27441_OK) return st;
    bq_delay(dev, BQ_CMD_DELAY_MS);

    uint8_t csum = bq_calc_block_checksum(in_buf);
    st = bq_write_bytes(dev, REG_BLOCK_DATA_CHECKSUM, &csum, 1U);
    if (st != BQ27441_OK) return st;
    bq_delay(dev, BQ_CHECKSUM_WRITE_DELAY_MS);
    return BQ27441_OK;
}

static void bq_apply_battery_cfg_to_state(uint8_t *state_block, const bq27441_battery_cfg_t *cfg) {
    uint16_t cap     = (cfg && cfg->design_capacity_mah > 0U)  ? cfg->design_capacity_mah  : DEFAULT_DESIGN_CAP_MAH;
    uint16_t energy  = (cfg && cfg->design_energy_mwh > 0U)    ? cfg->design_energy_mwh    : DEFAULT_DESIGN_ENERGY_MWH;
    uint16_t term_v  = (cfg && cfg->terminate_voltage_mv > 0U) ? cfg->terminate_voltage_mv : DEFAULT_TERM_VOLTAGE_MV;
    uint16_t taper_i = (cfg && cfg->taper_current_ma > 0U)     ? cfg->taper_current_ma     : DEFAULT_TAPER_CURRENT_MA;
    uint16_t taper_rate = (uint16_t)(((uint32_t)cap * 10UL) / taper_i);

    state_block[OFFSET_DESIGN_CAPACITY]       = (uint8_t)(cap >> 8);
    state_block[OFFSET_DESIGN_CAPACITY + 1]   = (uint8_t)(cap & 0xFFU);
    state_block[OFFSET_DESIGN_ENERGY]         = (uint8_t)(energy >> 8);
    state_block[OFFSET_DESIGN_ENERGY + 1]     = (uint8_t)(energy & 0xFFU);
    state_block[OFFSET_TERMINATE_VOLTAGE]     = (uint8_t)(term_v >> 8);
    state_block[OFFSET_TERMINATE_VOLTAGE + 1] = (uint8_t)(term_v & 0xFFU);
    state_block[OFFSET_TAPER_RATE]            = (uint8_t)(taper_rate >> 8);
    state_block[OFFSET_TAPER_RATE + 1]        = (uint8_t)(taper_rate & 0xFFU);
}

bq27441_status_t bq27441_init(bq27441_dev_t *dev, const bq27441_hal_t *hal,
                              const bq27441_battery_cfg_t *bat_cfg, bool force_cfg_update) {
    if (dev == NULL || hal == NULL || hal->i2c_write == NULL || hal->i2c_read == NULL || hal->delay_ms == NULL) {
        return BQ27441_ERR_NULL_PTR;
    }
    memset(dev, 0, sizeof(bq27441_dev_t));
    dev->hal = *hal;
    dev->i2c_addr = BQ27441_DEFAULT_I2C_ADDR;
    if (bat_cfg != NULL) dev->bat_cfg = *bat_cfg;

    bq_lock(dev);
    uint16_t dev_id = 0;
    bq27441_status_t st = bq_ctrl_read(dev, CTRL_DEVICE_TYPE, &dev_id);
    if (st != BQ27441_OK) { bq_unlock(dev); return st; }
    if (dev_id != BQ27441_DEVICE_ID) { bq_unlock(dev); return BQ27441_ERR_DEVICE_ID; }

    uint16_t flags = 0;
    st = bq_read_word(dev, REG_FLAGS, &flags);
    bq_unlock(dev);
    if (st != BQ27441_OK) return st;

    dev->is_initialized = true;
    if (((flags & BQ27441_FLAG_ITPOR) != 0U) || force_cfg_update) {
        bq27441_snapshot_t snap;
        st = bq27441_snapshot_build_default(dev, &dev->bat_cfg, &snap);
        if (st != BQ27441_OK) { dev->is_initialized = false; return st; }
        st = bq27441_snapshot_apply(dev, &snap, true);
        if (st != BQ27441_OK) { dev->is_initialized = false; return st; }
    }
    return BQ27441_OK;
}

bq27441_status_t bq27441_check_itpor(bq27441_dev_t *dev, bool *itpor_set) {
    if (dev == NULL || itpor_set == NULL) return BQ27441_ERR_NULL_PTR;
    uint16_t flags = 0;
    bq27441_status_t st = bq27441_get_flags(dev, &flags);
    if (st == BQ27441_OK) *itpor_set = ((flags & BQ27441_FLAG_ITPOR) != 0U);
    return st;
}

bq27441_status_t bq27441_soft_reset(bq27441_dev_t *dev) {
    if (dev == NULL) return BQ27441_ERR_NULL_PTR;
    if (!dev->is_initialized) return BQ27441_ERR_NOT_INIT;
    bq_lock(dev);
    bool was_sealed = true;
    (void)bq_is_sealed(dev, &was_sealed);
    bq27441_status_t st = bq_unseal(dev);
    if (st == BQ27441_OK) {
        st = bq_ctrl_write(dev, CTRL_SOFT_RESET);
        bq_delay(dev, BQ_CHECKSUM_WRITE_DELAY_MS);
        if (was_sealed) (void)bq_seal(dev);
    }
    bq_unlock(dev);
    return st;
}

bq27441_status_t bq27441_set_hibernate(bq27441_dev_t *dev, bool enable) {
    if (dev == NULL) return BQ27441_ERR_NULL_PTR;
    if (!dev->is_initialized) return BQ27441_ERR_NOT_INIT;
    bq_lock(dev);
    bq27441_status_t st = bq_ctrl_write(dev, enable ? CTRL_SET_HIBERNATE : CTRL_CLEAR_HIBERNATE);
    bq_unlock(dev);
    return st;
}

bq27441_status_t bq27441_get_voltage_mv(bq27441_dev_t *dev, uint16_t *mv) {
    if (dev == NULL || mv == NULL) return BQ27441_ERR_NULL_PTR;
    if (!dev->is_initialized) return BQ27441_ERR_NOT_INIT;
    bq_lock(dev);
    bq27441_status_t st = bq_read_word(dev, REG_VOLTAGE, mv);
    bq_unlock(dev);
    return st;
}

bq27441_status_t bq27441_get_current_ma(bq27441_dev_t *dev, int16_t *ma) {
    if (dev == NULL || ma == NULL) return BQ27441_ERR_NULL_PTR;
    if (!dev->is_initialized) return BQ27441_ERR_NOT_INIT;
    uint16_t raw = 0;
    bq_lock(dev);
    bq27441_status_t st = bq_read_word(dev, REG_AVERAGE_CURRENT, &raw);
    bq_unlock(dev);
    if (st == BQ27441_OK) *ma = (int16_t)raw;
    return st;
}

bq27441_status_t bq27441_get_power_mw(bq27441_dev_t *dev, int16_t *mw) {
    if (dev == NULL || mw == NULL) return BQ27441_ERR_NULL_PTR;
    if (!dev->is_initialized) return BQ27441_ERR_NOT_INIT;
    uint16_t raw = 0;
    bq_lock(dev);
    bq27441_status_t st = bq_read_word(dev, REG_AVERAGE_POWER, &raw);
    bq_unlock(dev);
    if (st == BQ27441_OK) *mw = (int16_t)raw;
    return st;
}

bq27441_status_t bq27441_get_soc(bq27441_dev_t *dev, uint16_t *soc) {
    if (dev == NULL || soc == NULL) return BQ27441_ERR_NULL_PTR;
    if (!dev->is_initialized) return BQ27441_ERR_NOT_INIT;
    bq_lock(dev);
    bq27441_status_t st = bq_read_word(dev, REG_STATE_OF_CHARGE, soc);
    bq_unlock(dev);
    return st;
}

bq27441_status_t bq27441_get_remaining_capacity_mah(bq27441_dev_t *dev, uint16_t *mah) {
    if (dev == NULL || mah == NULL) return BQ27441_ERR_NULL_PTR;
    if (!dev->is_initialized) return BQ27441_ERR_NOT_INIT;
    bq_lock(dev);
    bq27441_status_t st = bq_read_word(dev, REG_REMAINING_CAPACITY, mah);
    bq_unlock(dev);
    return st;
}

bq27441_status_t bq27441_get_full_capacity_mah(bq27441_dev_t *dev, uint16_t *mah) {
    if (dev == NULL || mah == NULL) return BQ27441_ERR_NULL_PTR;
    if (!dev->is_initialized) return BQ27441_ERR_NOT_INIT;
    bq_lock(dev);
    bq27441_status_t st = bq_read_word(dev, REG_FULL_CHARGE_CAPACITY, mah);
    bq_unlock(dev);
    return st;
}

bq27441_status_t bq27441_get_temperature_deci_c(bq27441_dev_t *dev, int16_t *deci_c) {
    if (dev == NULL || deci_c == NULL) return BQ27441_ERR_NULL_PTR;
    if (!dev->is_initialized) return BQ27441_ERR_NOT_INIT;
    uint16_t raw_dk = 0;
    bq_lock(dev);
    bq27441_status_t st = bq_read_word(dev, REG_TEMPERATURE, &raw_dk);
    bq_unlock(dev);
    if (st == BQ27441_OK) *deci_c = (int16_t)((int32_t)raw_dk - 2731L);
    return st;
}

bq27441_status_t bq27441_get_soh(bq27441_dev_t *dev, uint8_t *percent, bq27441_soh_status_t *status) {
    if (dev == NULL || percent == NULL) return BQ27441_ERR_NULL_PTR;
    if (!dev->is_initialized) return BQ27441_ERR_NOT_INIT;
    uint16_t raw = 0;
    bq_lock(dev);
    bq27441_status_t st = bq_read_word(dev, REG_STATE_OF_HEALTH, &raw);
    bq_unlock(dev);
    if (st == BQ27441_OK) {
        *percent = (uint8_t)(raw & 0xFFU);
        if (status != NULL) *status = (bq27441_soh_status_t)((raw >> 8) & 0xFFU);
    }
    return st;
}

bq27441_status_t bq27441_get_flags(bq27441_dev_t *dev, uint16_t *flags) {
    if (dev == NULL || flags == NULL) return BQ27441_ERR_NULL_PTR;
    if (!dev->is_initialized) return BQ27441_ERR_NOT_INIT;
    bq_lock(dev);
    bq27441_status_t st = bq_read_word(dev, REG_FLAGS, flags);
    bq_unlock(dev);
    return st;
}

bq27441_status_t bq27441_read_telemetry(bq27441_dev_t *dev, bq27441_telemetry_t *out) {
    if (dev == NULL || out == NULL) return BQ27441_ERR_NULL_PTR;
    if (!dev->is_initialized) return BQ27441_ERR_NOT_INIT;
    uint16_t raw = 0;
    bq27441_status_t st;

    bq_lock(dev);
    if ((st = bq_read_word(dev, REG_VOLTAGE, &out->voltage_mv)) != BQ27441_OK) goto exit;
    if ((st = bq_read_word(dev, REG_AVERAGE_CURRENT, &raw)) != BQ27441_OK) goto exit;
    out->current_avg_ma = (int16_t)raw;
    if ((st = bq_read_word(dev, REG_STANDBY_CURRENT, &raw)) != BQ27441_OK) goto exit;
    out->current_stby_ma = (int16_t)raw;
    if ((st = bq_read_word(dev, REG_MAX_LOAD_CURRENT, &raw)) != BQ27441_OK) goto exit;
    out->current_max_ma = (int16_t)raw;
    if ((st = bq_read_word(dev, REG_AVERAGE_POWER, &raw)) != BQ27441_OK) goto exit;
    out->power_avg_mw = (int16_t)raw;
    if ((st = bq_read_word(dev, REG_STATE_OF_CHARGE, &out->soc_percent)) != BQ27441_OK) goto exit;
    if ((st = bq_read_word(dev, REG_STATE_OF_CHARGE_UNFILTERED, &out->soc_unfiltered_percent)) != BQ27441_OK) goto exit;
    if ((st = bq_read_word(dev, REG_REMAINING_CAPACITY, &out->rem_capacity_mah)) != BQ27441_OK) goto exit;
    if ((st = bq_read_word(dev, REG_FULL_CHARGE_CAPACITY, &out->full_capacity_mah)) != BQ27441_OK) goto exit;
    if ((st = bq_read_word(dev, REG_NOMINAL_AVAILABLE_CAPACITY, &out->nom_capacity_mah)) != BQ27441_OK) goto exit;
    if ((st = bq_read_word(dev, REG_TEMPERATURE, &raw)) != BQ27441_OK) goto exit;
    out->temp_battery_deci_c = (int16_t)((int32_t)raw - 2731L);
    if ((st = bq_read_word(dev, REG_INTERNAL_TEMPERATURE, &raw)) != BQ27441_OK) goto exit;
    out->temp_internal_deci_c = (int16_t)((int32_t)raw - 2731L);
    if ((st = bq_read_word(dev, REG_STATE_OF_HEALTH, &raw)) != BQ27441_OK) goto exit;
    out->soh_percent = (uint8_t)(raw & 0xFFU);
    out->soh_status  = (bq27441_soh_status_t)((raw >> 8) & 0xFFU);
    st = bq_read_word(dev, REG_FLAGS, &out->flags);
exit:
    bq_unlock(dev);
    return st;
}

bq27441_status_t bq27441_snapshot_capture(bq27441_dev_t *dev, uint32_t timestamp_sec, bq27441_snapshot_t *snap) {
    if (dev == NULL || snap == NULL) return BQ27441_ERR_NULL_PTR;
    if (!dev->is_initialized) return BQ27441_ERR_NOT_INIT;

    memset(snap, 0, sizeof(bq27441_snapshot_t));
    snap->magic         = BQ27441_SNAPSHOT_MAGIC;
    snap->version       = BQ27441_SNAPSHOT_VERSION;
    snap->device_type   = BQ27441_DEVICE_ID;
    snap->timestamp_sec = timestamp_sec;

    bq_lock(dev);
    bool was_sealed = true;
    (void)bq_is_sealed(dev, &was_sealed);

    bq27441_status_t st = bq_unseal(dev);
    if (st != BQ27441_OK) { bq_unlock(dev); return st; }

    st = bq_read_block(dev, SUBCLASS_STATE, 0U, snap->state_block);
    if (st == BQ27441_OK) st = bq_read_block(dev, SUBCLASS_RA_RAM, 0U, snap->ra_block);
    if (was_sealed) (void)bq_seal(dev);
    bq_unlock(dev);

    if (st == BQ27441_OK) snap->crc32 = bq_calc_crc32(snap, offsetof(bq27441_snapshot_t, crc32));
    return st;
}

bq27441_status_t bq27441_snapshot_validate(const bq27441_snapshot_t *snap) {
    if (snap == NULL) return BQ27441_ERR_NULL_PTR;
    if (snap->magic != BQ27441_SNAPSHOT_MAGIC || snap->version != BQ27441_SNAPSHOT_VERSION ||
        snap->device_type != BQ27441_DEVICE_ID) return BQ27441_ERR_SNAPSHOT_FMT;
    if (snap->crc32 != bq_calc_crc32(snap, offsetof(bq27441_snapshot_t, crc32))) return BQ27441_ERR_SNAPSHOT_CRC;
    return BQ27441_OK;
}

bq27441_status_t bq27441_snapshot_apply(bq27441_dev_t *dev, const bq27441_snapshot_t *snap, bool run_resim) {
    if (dev == NULL || snap == NULL) return BQ27441_ERR_NULL_PTR;
    if (!dev->is_initialized) return BQ27441_ERR_NOT_INIT;

    bq27441_status_t st = bq27441_snapshot_validate(snap);
    if (st != BQ27441_OK) return st;

    bq_lock(dev);
    bool was_sealed = true;
    (void)bq_is_sealed(dev, &was_sealed);

    st = bq_enter_cfgupdate(dev);
    if (st != BQ27441_OK) { bq_unlock(dev); return st; }

    st = bq_write_block(dev, SUBCLASS_STATE, 0U, snap->state_block);
    if (st == BQ27441_OK) st = bq_write_block(dev, SUBCLASS_RA_RAM, 0U, snap->ra_block);
    if (st != BQ27441_OK) {
        (void)bq_exit_cfgupdate(dev, false, was_sealed);
        bq_unlock(dev);
        return st;
    }
    st = bq_exit_cfgupdate(dev, run_resim, was_sealed);
    bq_unlock(dev);
    return st;
}

bq27441_status_t bq27441_snapshot_build_default(bq27441_dev_t *dev, const bq27441_battery_cfg_t *bat_cfg,
                                                bq27441_snapshot_t *snap) {
    if (dev == NULL || snap == NULL) return BQ27441_ERR_NULL_PTR;
    bq27441_status_t st = bq27441_snapshot_capture(dev, 0U, snap);
    if (st != BQ27441_OK) return st;
    bq_apply_battery_cfg_to_state(snap->state_block, (bat_cfg != NULL) ? bat_cfg : &dev->bat_cfg);
    snap->crc32 = bq_calc_crc32(snap, offsetof(bq27441_snapshot_t, crc32));
    return BQ27441_OK;
}

bq27441_status_t bq27441_snapshot_export(bq27441_dev_t *dev, const bq27441_fs_io_t *fs_io, uint32_t timestamp_sec) {
    if (dev == NULL || fs_io == NULL || fs_io->write == NULL) return BQ27441_ERR_NULL_PTR;
    bq27441_snapshot_t snap;
    bq27441_status_t st = bq27441_snapshot_capture(dev, timestamp_sec, &snap);
    if (st != BQ27441_OK) return st;
    if (fs_io->write(&snap, sizeof(bq27441_snapshot_t), fs_io->fs_ctx) != 0) return BQ27441_ERR_STORAGE_IO;
    return BQ27441_OK;
}

bq27441_status_t bq27441_snapshot_import(bq27441_dev_t *dev, const bq27441_fs_io_t *fs_io,
                                         bool apply_to_chip, bool run_resim, bq27441_snapshot_t *out_snap) {
    if (fs_io == NULL || fs_io->read == NULL || (apply_to_chip && dev == NULL)) return BQ27441_ERR_NULL_PTR;
    bq27441_snapshot_t snap;
    if (fs_io->read(&snap, sizeof(bq27441_snapshot_t), fs_io->fs_ctx) != 0) return BQ27441_ERR_STORAGE_IO;
    bq27441_status_t st = bq27441_snapshot_validate(&snap);
    if (st != BQ27441_OK) return st;
    if (apply_to_chip) {
        st = bq27441_snapshot_apply(dev, &snap, run_resim);
        if (st != BQ27441_OK) return st;
    }
    if (out_snap != NULL) *out_snap = snap;
    return BQ27441_OK;
}
