/*
 * DinGrid — Core types, bounds, and data contracts (pure C99, zero heap)
 * Copyright 2026 vsvs11 — Apache License 2.0
 */
#ifndef DG_TYPES_H
#define DG_TYPES_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DG_API_VERSION_MAJOR    1U
#define DG_API_VERSION_MINOR    0U
#define DG_API_VERSION_PATCH    0U

/* Static sizing bounds — zero malloc/free anywhere inside DinGrid */
#define DG_MAX_SLOTS            12U
#define DG_MAX_CHANNELS         4U
#define DG_MAX_PEERS            16U
#define DG_NUM_FEATURES         6U
#define DG_NUM_OUTPUTS          4U
#define DG_LOG_RING_SIZE        64U

/* Guard-time bounds (microseconds) */
#define DG_GUARD_MIN_US         3000U
#define DG_GUARD_DEFAULT_US     12000U
#define DG_GUARD_MAX_US         45000U

/* Modulation safety bounds */
#define DG_TX_PWR_MIN_DBM       2
#define DG_TX_PWR_MAX_DBM       17
#define DG_SF_MIN               7
#define DG_SF_MAX               12

/* Default 433 MHz D-FTDMA channel plan (Hz) — 250 kHz spacing */
#define DG_CH0_FREQ_HZ          433125000UL
#define DG_CH1_FREQ_HZ          433375000UL
#define DG_CH2_FREQ_HZ          433625000UL
#define DG_CH3_FREQ_HZ          433875000UL

/* Weight & online-learning safety bounds */
#define DG_W_MIN                (-3.0f)
#define DG_W_MAX                ( 3.0f)
#define DG_ONLINE_LR            (0.008f)
#define DG_ROLLBACK_STREAK      5U
#define DG_ROLLBACK_REWARD_THR  (-0.35f)

/* Block 1: Per-peer 2-state Kalman filter state x = [offset_us, drift_ppm] */
typedef struct {
    bool     active;
    uint8_t  node_id;
    float    x_offset_us;
    float    x_drift_ppm;
    float    p00, p01, p10, p11;
    uint32_t last_update_ms;
    uint16_t samples;
} dg_kalman_peer_t;

/* Block 2: Per-channel EWMA + 2-state Markov (CLEAN <-> CONGESTED) */
typedef struct {
    uint32_t freq_hz;
    float    ewma_noise_dbm;
    float    ewma_snr_db;
    float    ewma_err_rate;
    float    p_clean_to_busy;
    float    p_busy_to_clean;
    float    p_busy;
    float    health_score;
    uint32_t rx_ok;
    uint32_t rx_err;
} dg_channel_est_t;

/* Block 3: Compact clamped perceptron + online adaptation state */
typedef struct {
    float    w[DG_NUM_OUTPUTS][DG_NUM_FEATURES];
    float    b[DG_NUM_OUTPUTS];
    float    last_features[DG_NUM_FEATURES];
    float    last_outputs[DG_NUM_OUTPUTS];
    float    ema_reward;
    uint32_t bad_streak;
    bool     rolled_back;
    uint32_t online_updates;
    uint32_t rollbacks;
} dg_policy_t;

/* Hardware-agnostic telemetry input fed before each superframe */
typedef struct {
    uint32_t now_ms;
    uint32_t superframe_idx;
    uint8_t  node_id;
    uint8_t  cluster_size;
    uint8_t  eco_mode;         /* 0=NORMAL, 1=POWER_SAVE, 2=CRITICAL */
    uint8_t  queue_depth;
    uint8_t  top_priority;     /* 0..3 */
    uint8_t  soc_percent;      /* 0..100 */
    uint16_t slot_bitmap;
    uint8_t  current_slot;
    uint8_t  current_ch;
    uint8_t  crc_err_delta;
    uint8_t  collision_delta;
} dg_telemetry_in_t;

/* Hardware-agnostic D-FTDMA schedule returned for the next superframe */
typedef struct {
    uint8_t  tx_slot;
    uint8_t  channel_idx;
    uint32_t freq_hz;
    uint8_t  sf;
    uint8_t  bw_idx;           /* 7 = 125 kHz */
    int8_t   tx_power_dbm;
    uint32_t guard_time_us;
    uint16_t rx_slot_mask;
    float    expected_quality;
    bool     used_rollback;
} dg_schedule_out_t;

/* Compact packed binary log record (20 bytes) for Pi 5 offline training */
typedef struct __attribute__((packed)) {
    uint32_t ts_ms;
    uint8_t  node_id;
    uint8_t  channel_idx;
    uint8_t  sf;
    int8_t   tx_power_dbm;
    int8_t   rssi_dbm;
    int8_t   snr_q2;           /* SNR * 4 */
    uint8_t  queue_depth;
    uint8_t  soc_percent;
    uint8_t  crc_err;
    uint8_t  collisions;
    int16_t  drift_ppm_q10;    /* drift_ppm * 10 */
    uint16_t guard_ms_q10;     /* guard_us / 100 */
    uint16_t reward_q1000;     /* 32768 + reward * 1000 */
} dg_bin_log_t;

/* Static binary ring buffer */
typedef struct {
    dg_bin_log_t items[DG_LOG_RING_SIZE];
    uint16_t     head;
    uint16_t     count;
    uint32_t     total_pushed;
} dg_log_ring_t;

/* Runtime diagnostics */
typedef struct {
    uint32_t schedules_computed;
    uint32_t online_updates;
    uint32_t rollbacks;
    uint32_t channel_switches;
    float    ema_reward;
    float    max_abs_drift_ppm;
    uint32_t last_guard_us;
    uint8_t  active_ch;
    uint8_t  active_slot;
    uint16_t log_count;
} dg_stats_t;

/* Complete self-contained DinGrid instance */
typedef struct {
    uint8_t          node_id;
    uint8_t          active_ch;
    uint8_t          active_slot;
    dg_kalman_peer_t peers[DG_MAX_PEERS];
    dg_channel_est_t channels[DG_MAX_CHANNELS];
    dg_policy_t      policy;
    dg_log_ring_t    log_ring;
    dg_stats_t       stats;
} dg_ctx_t;

#ifdef __cplusplus
}
#endif

#endif /* DG_TYPES_H */
