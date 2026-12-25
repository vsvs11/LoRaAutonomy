/*
 * DinGrid — Autonomous D-FTDMA Mathematical Scheduler Core
 *
 * Pure C99 black-box library: zero malloc/free, zero MCU/RTOS dependencies.
 * Suitable for ESP32 (LoRaAutonomy / LILYGO), STM32, and Linux/Pi 5 hosts.
 *
 * Copyright 2026 vsvs11 — Apache License 2.0
 */
#ifndef DINGRID_H
#define DINGRID_H

#include <stdint.h>
#include <stdbool.h>
#include "dingrid_weights.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Static architecture bounds (no heap allocation anywhere) */
#define DG_MAX_SLOTS            12U
#define DG_MAX_CHANNELS         4U
#define DG_MAX_PEERS            16U
#define DG_LOG_RING_SIZE        32U

/* Guard-time bounds in microseconds */
#define DG_GUARD_MIN_US         3000U
#define DG_GUARD_DEFAULT_US     12000U
#define DG_GUARD_MAX_US         45000U

/* Radio modulation bounds */
#define DG_TX_PWR_MIN_DBM       2
#define DG_TX_PWR_MAX_DBM       17
#define DG_SF_MIN               7
#define DG_SF_MAX               12

/* Default 433 MHz D-FTDMA channel plan (Hz) — 250 kHz spacing */
#define DG_CH0_FREQ_HZ          433125000UL
#define DG_CH1_FREQ_HZ          433375000UL
#define DG_CH2_FREQ_HZ          433625000UL
#define DG_CH3_FREQ_HZ          433875000UL

/* --- Per-peer 2-state Kalman filter: x = [offset_us, drift_ppm] --- */
typedef struct {
    bool     active;
    uint8_t  node_id;
    float    x_offset_us;
    float    x_drift_ppm;
    float    p00, p01, p10, p11;
    uint32_t last_update_ms;
    uint16_t samples;
} dg_kalman_peer_t;

/* --- Per-channel EWMA + 2-state Markov congestion estimator --- */
typedef struct {
    uint32_t freq_hz;
    float    ewma_noise_dbm;
    float    ewma_snr_db;
    float    ewma_err_rate;
    /* 2-state Markov transition probabilities: 0=CLEAN, 1=CONGESTED */
    float    p_clean_to_busy;
    float    p_busy_to_clean;
    float    p_busy;           /* Posterior probability channel is congested */
    float    health_score;     /* [0.0 .. 1.0], higher = cleaner */
    uint32_t rx_ok;
    uint32_t rx_err;
} dg_channel_est_t;

/* --- Telemetry input fed by firmware shell before each superframe --- */
typedef struct {
    uint32_t now_ms;
    uint32_t superframe_idx;
    uint8_t  node_id;
    uint8_t  cluster_size;
    uint8_t  eco_mode;         /* 0=NORMAL, 1=POWER_SAVE, 2=CRITICAL */
    uint8_t  queue_depth;      /* Pending TX frames */
    uint8_t  top_priority;     /* 0=low .. 3=critical */
    uint8_t  soc_percent;      /* 0..100 */
    uint16_t slot_bitmap;      /* Occupied slots mask from mesh */
    uint8_t  current_slot;
    uint8_t  current_ch;
    uint8_t  crc_err_delta;    /* Errors since last superframe */
    uint8_t  collision_delta;  /* Collisions/NACKs since last superframe */
} dg_telemetry_in_t;

/* --- Schedule output produced by DinGrid for the next superframe --- */
typedef struct {
    uint8_t  tx_slot;
    uint8_t  channel_idx;
    uint32_t freq_hz;
    uint8_t  sf;
    uint8_t  bw_idx;           /* 7 = 125 kHz */
    int8_t   tx_power_dbm;
    uint32_t guard_time_us;
    uint16_t rx_slot_mask;     /* Active slots to listen on */
    float    expected_quality; /* [0..1] confidence score */
    bool     used_rollback;
} dg_schedule_out_t;

/* --- Compact binary log record for Pi 5 offline training (20 bytes) --- */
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
    uint16_t reward_q1000;     /* scaled reward (biased +32768) */
} dg_bin_log_t;

/* --- Scheduler runtime statistics --- */
typedef struct {
    uint32_t schedules_computed;
    uint32_t online_updates;
    uint32_t rollbacks;
    uint32_t channel_switches;
    float    ema_reward;
    float    max_abs_drift_ppm;
    uint32_t last_guard_us;
    uint8_t  active_ch;
} dg_stats_t;

/* --- Complete DinGrid black-box context (static allocation) --- */
typedef struct {
    uint8_t          node_id;
    uint8_t          active_ch;
    uint8_t          active_slot;
    float            w[DG_NUM_OUTPUTS][DG_NUM_FEATURES];
    float            b[DG_NUM_OUTPUTS];
    float            last_features[DG_NUM_FEATURES];
    float            last_outputs[DG_NUM_OUTPUTS];
    float            ema_reward;
    uint32_t         bad_streak;
    bool             rolled_back;
    dg_kalman_peer_t peers[DG_MAX_PEERS];
    dg_channel_est_t channels[DG_MAX_CHANNELS];
    dg_bin_log_t     log_ring[DG_LOG_RING_SIZE];
    uint8_t          log_head;
    uint8_t          log_count;
    dg_stats_t       stats;
} dg_ctx_t;

/* --- Public Black-Box C99 API --- */
void dg_init(dg_ctx_t *ctx, uint8_t node_id);
void dg_reset_to_base(dg_ctx_t *ctx);

/* Feed timing error observation (us) from a peer to update Kalman filter */
void dg_ingest_peer_timing(dg_ctx_t *ctx,
                           uint8_t peer_id,
                           float offset_meas_us,
                           uint32_t now_ms);

/* Feed RF channel observation (RSSI/noise/SNR/error) to update EWMA + Markov */
void dg_ingest_channel_sample(dg_ctx_t *ctx,
                              uint8_t ch_idx,
                              float rssi_or_noise_dbm,
                              float snr_db,
                              bool crc_ok);

/* Compute deterministic D-FTDMA schedule for the next superframe */
void dg_compute_schedule(dg_ctx_t *ctx,
                         const dg_telemetry_in_t *in,
                         dg_schedule_out_t *out);

/* Perform safe, clamped online adaptation step using observed reward [-1..+1] */
void dg_online_update(dg_ctx_t *ctx,
                      float pdr,
                      float norm_energy,
                      float norm_collisions,
                      float *out_reward);

void dg_get_stats(const dg_ctx_t *ctx, dg_stats_t *out);

/* Utility: deterministic hash tie-breaker shared by all nodes */
uint32_t dg_hash_u32(uint32_t x);

#ifdef __cplusplus
}
#endif

#endif /* DINGRID_H */
