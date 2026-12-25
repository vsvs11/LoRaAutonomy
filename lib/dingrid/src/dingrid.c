/*
 * DinGrid — Top-Level Hardware-Agnostic C99 Facade Implementation
 * Copyright 2026 vsvs11 — Apache License 2.0
 */
#include "dingrid/dingrid.h"
#include <math.h>
#include <string.h>

static float dg_clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

void dg_init_with_freqs(dg_ctx_t *ctx,
                        uint8_t node_id,
                        const uint32_t freqs_hz[DG_MAX_CHANNELS]) {
    if (ctx == NULL) return;
    memset(ctx, 0, sizeof(*ctx));
    ctx->node_id     = node_id;
    ctx->active_ch   = 0;
    ctx->active_slot = (uint8_t)(node_id % DG_MAX_SLOTS);
    if (ctx->active_slot == 0) ctx->active_slot = 1;

    dg_kalman_init(ctx->peers);
    dg_channel_init(ctx->channels, freqs_hz);
    dg_policy_reset_to_base(&ctx->policy);
    dg_log_init(&ctx->log_ring);

    ctx->stats.last_guard_us = DG_GUARD_DEFAULT_US;
    ctx->stats.active_ch     = 0;
    ctx->stats.active_slot   = ctx->active_slot;
}

void dg_init(dg_ctx_t *ctx, uint8_t node_id) {
    dg_init_with_freqs(ctx, node_id, NULL);
}

void dg_reset_to_base(dg_ctx_t *ctx) {
    if (ctx == NULL) return;
    dg_policy_reset_to_base(&ctx->policy);
}

void dg_ingest_peer_timing(dg_ctx_t *ctx,
                           uint8_t peer_id,
                           float offset_meas_us,
                           uint32_t now_ms) {
    if (ctx == NULL) return;
    dg_kalman_update(ctx->peers, ctx->node_id, peer_id, offset_meas_us, now_ms);
}

void dg_ingest_channel_sample(dg_ctx_t *ctx,
                              uint8_t ch_idx,
                              float rssi_or_noise_dbm,
                              float snr_db,
                              bool crc_ok) {
    if (ctx == NULL) return;
    dg_channel_update(ctx->channels, ch_idx, rssi_or_noise_dbm, snr_db, crc_ok);
}

void dg_compute_schedule(dg_ctx_t *ctx,
                         const dg_telemetry_in_t *in,
                         dg_schedule_out_t *out) {
    if (ctx == NULL || in == NULL || out == NULL) return;
    memset(out, 0, sizeof(*out));

    float max_drift_ppm = 0.0f;
    dg_kalman_worst_case(ctx->peers, &max_drift_ppm, NULL);
    ctx->stats.max_abs_drift_ppm = max_drift_ppm;

    float cur_snr = ctx->channels[ctx->active_ch].ewma_snr_db;
    float feat[DG_NUM_FEATURES];
    feat[0] = dg_clampf((float)in->queue_depth / 12.0f, 0.0f, 1.0f);
    feat[1] = dg_clampf((float)in->top_priority / 3.0f, 0.0f, 1.0f);
    feat[2] = dg_clampf((cur_snr + 12.0f) / 22.0f, 0.0f, 1.0f);
    feat[3] = dg_clampf((float)in->soc_percent / 100.0f, 0.0f, 1.0f);
    feat[4] = dg_clampf((float)in->cluster_size / (float)DG_MAX_SLOTS, 0.0f, 1.0f);
    feat[5] = dg_clampf((float)(in->collision_delta + in->crc_err_delta) / 4.0f, 0.0f, 1.0f);

    float raw_out[DG_NUM_OUTPUTS];
    dg_policy_infer(&ctx->policy, feat, raw_out);

    /* Power & SF mapping with hard ECO caps */
    int pwr = DG_TX_PWR_MIN_DBM +
              (int)lroundf(0.5f * (raw_out[0] + 1.0f) * (float)(DG_TX_PWR_MAX_DBM - DG_TX_PWR_MIN_DBM));
    if (in->eco_mode == 1U && pwr > 12) pwr = 12;
    if (in->eco_mode >= 2U) pwr = DG_TX_PWR_MIN_DBM;

    int sf = DG_SF_MIN +
             (int)lroundf(0.5f * (raw_out[1] + 1.0f) * (float)(DG_SF_MAX - DG_SF_MIN));
    if (in->eco_mode >= 1U && sf > 9) sf = 9;

    /* Dynamic FDMA channel */
    float switch_urg = 0.5f * (raw_out[2] + 1.0f);
    bool switched = false;
    uint8_t ch = dg_channel_select(ctx->channels, ctx->active_ch, switch_urg,
                                   in->node_id, in->superframe_idx, &switched);
    if (switched) {
        ctx->stats.channel_switches++;
        ctx->active_ch = ch;
    }

    /* Dynamic Guard Time from Kalman drift estimator */
    float guard_bias_us = (raw_out[3] * 0.5f + 0.5f) * 6000.0f;
    uint32_t guard_us = dg_kalman_guard_time_us(ctx->peers, 3.6f, guard_bias_us);

    /* Coordinator-free slot selection */
    bool need_hop = (in->collision_delta > 0U);
    uint8_t tx_slot = (in->current_slot == 0U)
                      ? 0U
                      : dg_scheduler_pick_slot(in->slot_bitmap, in->current_slot,
                                               in->node_id, in->superframe_idx, need_hop);
    ctx->active_slot = tx_slot;

    out->tx_slot          = tx_slot;
    out->channel_idx      = ch;
    out->freq_hz          = ctx->channels[ch].freq_hz;
    out->sf               = (uint8_t)dg_clampf((float)sf, (float)DG_SF_MIN, (float)DG_SF_MAX);
    out->bw_idx           = 7U;
    out->tx_power_dbm     = (int8_t)dg_clampf((float)pwr, (float)DG_TX_PWR_MIN_DBM, (float)DG_TX_PWR_MAX_DBM);
    out->guard_time_us    = guard_us;
    out->rx_slot_mask     = (uint16_t)(in->slot_bitmap & (uint16_t)~(1U << tx_slot));
    out->expected_quality = ctx->channels[ch].health_score;
    out->used_rollback    = ctx->policy.rolled_back;

    dg_bin_log_t entry = {
        .ts_ms         = in->now_ms,
        .node_id       = in->node_id,
        .channel_idx   = ch,
        .sf            = out->sf,
        .tx_power_dbm  = out->tx_power_dbm,
        .rssi_dbm      = (int8_t)dg_clampf(ctx->channels[ch].ewma_noise_dbm, -127.0f, 0.0f),
        .snr_q2        = (int8_t)dg_clampf(cur_snr * 4.0f, -127.0f, 127.0f),
        .queue_depth   = in->queue_depth,
        .soc_percent   = in->soc_percent,
        .crc_err       = in->crc_err_delta,
        .collisions    = in->collision_delta,
        .drift_ppm_q10 = (int16_t)dg_clampf(max_drift_ppm * 10.0f, -32767.0f, 32767.0f),
        .guard_ms_q10  = (uint16_t)(guard_us / 100U),
        .reward_q1000  = (uint16_t)dg_clampf(32768.0f + ctx->policy.ema_reward * 1000.0f, 0.0f, 65535.0f)
    };
    dg_log_push(&ctx->log_ring, &entry);

    ctx->stats.schedules_computed++;
    ctx->stats.last_guard_us = guard_us;
    ctx->stats.active_ch     = ch;
    ctx->stats.active_slot   = tx_slot;
    ctx->stats.log_count     = ctx->log_ring.count;
}

void dg_online_update(dg_ctx_t *ctx,
                      float pdr,
                      float norm_energy,
                      float norm_collisions,
                      float *out_reward) {
    if (ctx == NULL) return;
    float r = dg_policy_online_update(&ctx->policy, pdr, norm_energy, norm_collisions);
    if (out_reward) *out_reward = r;
    ctx->stats.online_updates = ctx->policy.online_updates;
    ctx->stats.rollbacks      = ctx->policy.rollbacks;
    ctx->stats.ema_reward     = ctx->policy.ema_reward;
}

uint16_t dg_export_logs(const dg_ctx_t *ctx, dg_bin_log_t *out, uint16_t max_items) {
    if (ctx == NULL) return 0U;
    return dg_log_export(&ctx->log_ring, out, max_items);
}

void dg_get_stats(const dg_ctx_t *ctx, dg_stats_t *out) {
    if (ctx == NULL || out == NULL) return;
    *out = ctx->stats;
}
