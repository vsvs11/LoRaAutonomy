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

#ifndef BQ27441_G1_H
#define BQ27441_G1_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BQ27441_DEFAULT_I2C_ADDR    0x55U
#define BQ27441_DEVICE_ID           0x0421U
#define BQ27441_BLOCK_SIZE          32U
#define BQ27441_SNAPSHOT_MAGIC      0x42513431UL  /* "BQ41" */
#define BQ27441_SNAPSHOT_VERSION    1U

#define BQ27441_FLAG_DSG            (1U << 0)
#define BQ27441_FLAG_SOCF           (1U << 1)
#define BQ27441_FLAG_SOC1           (1U << 2)
#define BQ27441_FLAG_BAT_DET        (1U << 3)
#define BQ27441_FLAG_CFGUPMODE      (1U << 4)
#define BQ27441_FLAG_ITPOR          (1U << 5)
#define BQ27441_FLAG_OCVTAKEN       (1U << 7)
#define BQ27441_FLAG_CHG            (1U << 8)
#define BQ27441_FLAG_FC             (1U << 9)
#define BQ27441_FLAG_UT             (1U << 14)
#define BQ27441_FLAG_OT             (1U << 15)

typedef enum {
    BQ27441_OK               = 0,
    BQ27441_ERR_NULL_PTR     = -1,
    BQ27441_ERR_NOT_INIT     = -2,
    BQ27441_ERR_I2C          = -3,
    BQ27441_ERR_DEVICE_ID    = -4,
    BQ27441_ERR_TIMEOUT      = -5,
    BQ27441_ERR_CHECKSUM     = -6,
    BQ27441_ERR_SNAPSHOT_FMT = -7,
    BQ27441_ERR_SNAPSHOT_CRC = -8,
    BQ27441_ERR_STORAGE_IO   = -9
} bq27441_status_t;

typedef enum {
    BQ27441_SOH_NOT_VALID  = 0x00,
    BQ27441_SOH_INSTANT    = 0x01,
    BQ27441_SOH_INITIAL    = 0x02,
    BQ27441_SOH_READY      = 0x03
} bq27441_soh_status_t;

typedef struct {
    int  (*i2c_write)(uint8_t addr, uint8_t reg, const uint8_t *data, size_t len, void *ctx);
    int  (*i2c_read)(uint8_t addr, uint8_t reg, uint8_t *data, size_t len, void *ctx);
    void (*delay_ms)(uint32_t ms, void *ctx);
    void (*lock)(void *ctx);
    void (*unlock)(void *ctx);
    void *user_ctx;
} bq27441_hal_t;

typedef struct {
    uint16_t design_capacity_mah;
    uint16_t design_energy_mwh;
    uint16_t terminate_voltage_mv;
    uint16_t taper_current_ma;
} bq27441_battery_cfg_t;

typedef struct {
    bq27441_hal_t         hal;
    uint8_t               i2c_addr;
    bq27441_battery_cfg_t bat_cfg;
    bool                  is_initialized;
} bq27441_dev_t;

typedef struct {
    uint16_t             voltage_mv;
    int16_t              current_avg_ma;
    int16_t              current_stby_ma;
    int16_t              current_max_ma;
    int16_t              power_avg_mw;
    uint16_t             soc_percent;
    uint16_t             soc_unfiltered_percent;
    uint16_t             rem_capacity_mah;
    uint16_t             full_capacity_mah;
    uint16_t             nom_capacity_mah;
    int16_t              temp_battery_deci_c;
    int16_t              temp_internal_deci_c;
    uint8_t              soh_percent;
    bq27441_soh_status_t soh_status;
    uint16_t             flags;
} bq27441_telemetry_t;

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t device_type;
    uint32_t timestamp_sec;
    uint8_t  state_block[BQ27441_BLOCK_SIZE];
    uint8_t  ra_block[BQ27441_BLOCK_SIZE];
    uint32_t crc32;
} bq27441_snapshot_t;

typedef struct {
    int (*write)(const void *buf, size_t len, void *fs_ctx);
    int (*read)(void *buf, size_t len, void *fs_ctx);
    void *fs_ctx;
} bq27441_fs_io_t;

bq27441_status_t bq27441_init(bq27441_dev_t *dev, const bq27441_hal_t *hal,
                              const bq27441_battery_cfg_t *bat_cfg, bool force_cfg_update);
bq27441_status_t bq27441_check_itpor(bq27441_dev_t *dev, bool *itpor_set);
bq27441_status_t bq27441_soft_reset(bq27441_dev_t *dev);
bq27441_status_t bq27441_set_hibernate(bq27441_dev_t *dev, bool enable);

bq27441_status_t bq27441_get_voltage_mv(bq27441_dev_t *dev, uint16_t *mv);
bq27441_status_t bq27441_get_current_ma(bq27441_dev_t *dev, int16_t *ma);
bq27441_status_t bq27441_get_power_mw(bq27441_dev_t *dev, int16_t *mw);
bq27441_status_t bq27441_get_soc(bq27441_dev_t *dev, uint16_t *soc);
bq27441_status_t bq27441_get_remaining_capacity_mah(bq27441_dev_t *dev, uint16_t *mah);
bq27441_status_t bq27441_get_full_capacity_mah(bq27441_dev_t *dev, uint16_t *mah);
bq27441_status_t bq27441_get_temperature_deci_c(bq27441_dev_t *dev, int16_t *deci_c);
bq27441_status_t bq27441_get_soh(bq27441_dev_t *dev, uint8_t *percent, bq27441_soh_status_t *status);
bq27441_status_t bq27441_get_flags(bq27441_dev_t *dev, uint16_t *flags);
bq27441_status_t bq27441_read_telemetry(bq27441_dev_t *dev, bq27441_telemetry_t *out);

bq27441_status_t bq27441_snapshot_capture(bq27441_dev_t *dev, uint32_t timestamp_sec, bq27441_snapshot_t *snap);
bq27441_status_t bq27441_snapshot_validate(const bq27441_snapshot_t *snap);
bq27441_status_t bq27441_snapshot_apply(bq27441_dev_t *dev, const bq27441_snapshot_t *snap, bool run_resim);
bq27441_status_t bq27441_snapshot_build_default(bq27441_dev_t *dev, const bq27441_battery_cfg_t *bat_cfg,
                                                bq27441_snapshot_t *snap);
bq27441_status_t bq27441_snapshot_export(bq27441_dev_t *dev, const bq27441_fs_io_t *fs_io, uint32_t timestamp_sec);
bq27441_status_t bq27441_snapshot_import(bq27441_dev_t *dev, const bq27441_fs_io_t *fs_io,
                                         bool apply_to_chip, bool run_resim, bq27441_snapshot_t *out_snap);

#ifdef __cplusplus
}
#endif

#endif /* BQ27441_G1_H */
