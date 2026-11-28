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

#ifndef ATGM336H_H
#define ATGM336H_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ATGM_MODE_GPS                   1
#define ATGM_MODE_BDS                   2
#define ATGM_MODE_GPS_BDS               3
#define ATGM_MODE_GLONASS               4
#define ATGM_MODE_GPS_GLONASS           5
#define ATGM_MODE_BDS_GLONASS           6
#define ATGM_MODE_ALL                   7

#define RESET_HOT                       0
#define RESET_WARM                      1
#define RESET_COLD                      2

#define ATGM_ANT_UNKNOWN                0
#define ATGM_ANT_OK                     1
#define ATGM_ANT_OPEN                   2
#define ATGM_ANT_SHORT                  3

typedef struct {
    uint16_t year;
    uint8_t  month;
    uint8_t  day;
    uint8_t  hour;
    uint8_t  minute;
    uint8_t  second;
    uint16_t millisecond;
} atgm_utc_t;

typedef struct {
    int64_t  last_pps_us;       /* esp_timer_get_time() at latest rising edge */
    int32_t  period_us;         /* Measured interval between last two pulses */
    int32_t  jitter_us;         /* Instantaneous deviation from 1,000,000 us */
    float    drift_ppm;         /* Filtered local crystal frequency drift (PPM) */
    uint32_t pulse_count;       /* Total captured PPS edges */
    bool     locked;            /* True if pulse arrived within last 1.2s */
} atgm_pps_t;

typedef struct {
    bool       fix_valid;
    uint8_t    fix_quality;     /* 0: Invalid, 1: GNSS, 2: DGPS */
    uint8_t    fix_dimension;   /* 1: None, 2: 2D, 3: 3D */

    double     latitude;
    double     longitude;
    float      altitude;
    float      geoid_sep;

    int32_t    lat_scaled;      /* Latitude * 1e6 */
    int32_t    lon_scaled;      /* Longitude * 1e6 */
    int32_t    alt_cm;

    float      speed_knots;
    float      speed_mps;
    float      course_deg;

    float      pdop;
    float      hdop;
    float      vdop;
    uint16_t   hdop_q8_8;

    uint8_t    sats_used;
    uint8_t    sats_view_gps;
    uint8_t    sats_view_bds;
    uint8_t    sats_view_glo;
    uint8_t    max_snr;
    uint8_t    antenna_status;

    atgm_utc_t utc;
    uint32_t   raw_time;
    uint32_t   raw_date;
    uint64_t   unix_epoch;
    int64_t    last_update_us;

    uint32_t   rx_sentences;
    uint32_t   crc_errors;
} atgm_data_t;

typedef struct {
    int baud_rate;
    int nav_mode;
    int update_rate_hz;
    int pps_gpio;               /* -1 to disable, 0 to use config.h default */
    int pps_led_gpio;           /* -1 to disable */
} atgm_config_t;

int  atgm_init(atgm_config_t *config);
void atgm_send_cmd(const char *cmd);
int  atgm_receive_packet(uint8_t *buf, int size);
int  atgm_receive_line(char *buf, int max_size);
void atgm_set_mode(int nav_mode);
void atgm_set_update_rate(int rate_hz);
void atgm_set_baudrate(int baud);
void atgm_set_nmea_filter(uint8_t gga, uint8_t gll, uint8_t gsa, uint8_t gsv,
                          uint8_t rmc, uint8_t vtg, uint8_t zda, uint8_t txt);
void atgm_save_config(void);
void atgm_reset(int reset_type);
void atgm_sleep(void);
void atgm_wakeup(void);
void atgm_close(void);

bool atgm_get_data(atgm_data_t *out_data);
bool atgm_get_pps(atgm_pps_t *out_pps);
bool atgm_wait_pps(uint32_t timeout_ms, int64_t *out_edge_us);
bool atgm_get_synced_unix_us(uint64_t *out_unix_us);

#ifdef __cplusplus
}
#endif

#endif /* ATGM336H_H */
