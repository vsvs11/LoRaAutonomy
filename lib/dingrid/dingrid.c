/*
 * DinGrid — Autonomous D-FTDMA Mathematical Scheduler Core (Pure C99)
 *
 * Three deterministic math blocks with zero dynamic allocation:
 *   1. 2-state Kalman filter per peer (offset_us, drift_ppm) -> dynamic Guard Time
 *   2. EWMA + 2-state Markov chain per RF channel -> interference-aware FDMA
 *   3. Compact clamped perceptron + deterministic tie-break -> (TX Pwr, SF, Slot, CH)
 *
 * Copyright 2026 vsvs11 — Apache License 2.0
 */
#include "dingrid.h"
#include <math.h>
#include <string.h>

static const uint32_t s_default_freqs[DG_MAX_CHANNELS] = {
    DG_CH0_FREQ_HZ, DG_CH1_FREQ_HZ, DG_CH2_FREQ_HZ, DG_CH3_FREQ_HZ
};

static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static float tanhf_safe(float x) {
    x = clampf(x, -6.0f, 6.0f);
    return tanhf(x);
}

/* Deterministic SplitMix32 hash for coordinator-free tie breaking */
uint32_t dg_hash_u32(uint32_t x) {
    x += 0x9E3779B9UL;
    x = (x ^ (x >> 16)) * 0x85EBCA6BUL;
    x = (x ^ (x >> 13)) * 0xC2B2AE35UL;
    return x ^ (x >> 16);
}

void dg_reset_to_base(dg_ctx_t *ctx) {
    if (ctx == NULL) return;
    for (uint32_t o = 0; o < DG_NUM_OUTPUTS; o++) {
        for (uint32_t f = 0; f < DG_NUM_FEATURES; f++) {
            ctx->w[o][f] = clampf(DG_BASE_W[o][f], DG_W_MIN, DG_W_MAX);
        }
        ctx->b[o] = clampf(DG_BASE_B[o], DG_W_MIN, DG_W_MAX);
    }
    ctx->ema_reward  = 0.0f;
    ctx->bad_streak  = 0;
    ctx->rolled_back = false;
}

void dg_init(dg_ctx_t *ctx, uint8_t node_id) {
    if (ctx == NULL) return;
    memset(ctx, 0, sizeof(*ctx));
    ctx->node_id     = node_id;
    ctx->active_ch   = 0;
    ctx->active_slot = (uint8_t)(node_id % DG_MAX_SLOTS);
    if (ctx->active_slot == 0) ctx->active_slot = 1;

    dg_reset_to_base(ctx);

    for (uint32_t c = 0; c < DG_MAX_CHANNELS; c++) {
        dg_channel_est_t *ch = &ctx->channels[c];
        ch->freq_hz         = s_default_freqs[c];
        ch->ewma_noise_dbm  = -112.0f;
        ch->ewma_snr_db     = 8.0f;
        ch->ewma_err_rate   = 0.0f;
        ch->p_clean_to_busy = 0.08f;
        ch->p_busy_to_clean = 0.25f;
        ch->p_busy          = 0.10f;
        ch->health_score    = 0.90f;
    }

    ctx->stats.last_guard_us = DG_GUARD_DEFAULT_US;
    ctx->stats.active_ch     = 0;
}

/* --- Block 1: 2-state Kalman Filter [offset_us, drift_ppm] --- */
static dg_kalman_peer_t *find_or_alloc_peer(dg_ctx_t *ctx, uint8_t peer_id, uint32_t now_ms) {
    int free_idx = -1;
    int oldest_idx = 0;
    uint32_t oldest_age = 0;

    for (int i = 0; i < (int)DG_MAX_PEERS; i++) {
        if (ctx->peers[i].active && ctx->peers[i].node_id == peer_id) {
            return &ctx->peers[i];
        }
        if (!ctx->peers[i].active && free_idx < 0) {
            free_idx = i;
        }
        uint32_t age = now_ms - ctx->peers[i].last_update_ms;
        if (age >= oldest_age) {
            oldest_age = age;
            oldest_idx = i;
        }
    }

    int idx = (free_idx >= 0) ? free_idx : oldest_idx;
    dg_kalman_peer_t *p = &ctx->peers[idx];
    memset(p, 0, sizeof(*p));
    p->active         = true;
    p->node_id        = peer_id;
    p->p00            = 500.0f;
    p->p11            = 50.0f;
    p->last_update_ms = now_ms;
    return p;
}

void dg_ingest_peer_timing(dg_ctx_t *ctx,
                           uint8_t peer_id,
                           float offset_meas_us,
                           uint32_t now_ms) {
    if (ctx == NULL || peer_id == 0 || peer_id == ctx->node_id) return;

    dg_kalman_peer_t *p = find_or_alloc_peer(ctx, peer_id, now_ms);
    if (p->samples == 0) {
        p->x_offset_us    = clampf(offset_meas_us, -50000.0f, 50000.0f);
        p->x_drift_ppm    = 0.0f;
        p->last_update_ms = now_ms;
        p->samples        = 1;
        return;
    }

    float dt_s = (float)(now_ms - p->last_update_ms) * 0.001f;
    if (dt_s < 0.05f) dt_s = 0.05f;
    if (dt_s > 60.0f) dt_s = 60.0f;
    p->last_update_ms = now_ms;

    /* State prediction: offset += drift_ppm * dt_s (since 1 ppm * 1 s = 1 us) */
    float x0 = p->x_offset_us + p->x_drift_ppm * dt_s;
    float x1 = p->x_drift_ppm;

    /* Covariance prediction: P = F*P*F^T + Q */
    float p00 = p->p00 + dt_s * (p->p10 + p->p01) + dt_s * dt_s * p->p11 + DG_KF_Q_OFFSET;
    float p01 = p->p01 + dt_s * p->p11;
    float p10 = p->p10 + dt_s * p->p11;
    float p11 = p->p11 + DG_KF_Q_DRIFT;

    /* Measurement update: z = offset_meas_us, H = [1, 0] */
    float y = clampf(offset_meas_us, -50000.0f, 50000.0f) - x0;
    float s = p00 + DG_KF_R_MEAS;
    float k0 = p00 / s;
    float k1 = p10 / s;

    p->x_offset_us = clampf(x0 + k0 * y, -50000.0f, 50000.0f);
    p->x_drift_ppm = clampf(x1 + k1 * y, -250.0f, 250.0f);

    p->p00 = (1.0f - k0) * p00;
    p->p01 = (1.0f - k0) * p01;
    p->p10 = p10 - k1 * p00;
    p->p11 = p11 - k1 * p01;
    if (p->p00 < 1.0f) p->p00 = 1.0f;
    if (p->p11 < 0.01f) p->p11 = 0.01f;

    if (p->samples < 65535U) p->samples++;
}

/* --- Block 2: EWMA + 2-State Markov Channel Estimator --- */
void dg_ingest_channel_sample(dg_ctx_t *ctx,
                              uint8_t ch_idx,
                              float rssi_or_noise_dbm,
                              float snr_db,
                              bool crc_ok) {
    if (ctx == NULL || ch_idx >= DG_MAX_CHANNELS) return;
    dg_channel_est_t *ch = &ctx->channels[ch_idx];

    const float alpha = 0.22f;
    if (crc_ok) {
        ch->rx_ok++;
        ch->ewma_snr_db   = (1.0f - alpha) * ch->ewma_snr_db   + alpha * clampf(snr_db, -20.0f, 15.0f);
        ch->ewma_err_rate = (1.0f - alpha) * ch->ewma_err_rate + alpha * 0.0f;
    } else {
        ch->rx_err++;
        ch->ewma_noise_dbm = (1.0f - alpha) * ch->ewma_noise_dbm + alpha * clampf(rssi_or_noise_dbm, -130.0f, -40.0f);
        ch->ewma_snr_db    = (1.0f - alpha) * ch->ewma_snr_db    + alpha * clampf(snr_db, -20.0f, 15.0f);
        ch->ewma_err_rate  = (1.0f - alpha) * ch->ewma_err_rate  + alpha * 1.0f;
    }

    /* Markov state prediction step */
    float p_pred = ch->p_busy * (1.0f - ch->p_busy_to_clean) +
                   (1.0f - ch->p_busy) * ch->p_clean_to_busy;

    /* Bayesian observation likelihood (bad if CRC fail or low SNR / high noise) */
    bool obs_busy = (!crc_ok) || (snr_db < -2.0f) || (ch->ewma_noise_dbm > -92.0f);
    float lik_busy  = obs_busy ? 0.85f : 0.15f;
    float lik_clean = obs_busy ? 0.20f : 0.88f;

    float num = p_pred * lik_busy;
    float den = num + (1.0f - p_pred) * lik_clean;
    ch->p_busy = clampf((den > 1e-6f) ? (num / den) : p_pred, 0.01f, 0.99f);

    /* Composite health score in [0..1] */
    float snr_norm   = clampf((ch->ewma_snr_db + 12.0f) / 22.0f, 0.0f, 1.0f);
    float noise_norm = clampf((-80.0f - ch->ewma_noise_dbm) / 40.0f, 0.0f, 1.0f);
    float clean_prob = 1.0f - ch->p_busy;
    ch->health_score = clampf(0.45f * clean_prob + 0.35f * snr_norm + 0.20f * noise_norm, 0.0f, 1.0f);
}

/* --- Block 3: Compact Clamped Perceptron & Deterministic D-FTDMA Scheduler --- */
static uint8_t select_best_channel(const dg_ctx_t *ctx,
                                   float switch_urgency,
                                   uint32_t sf_idx,
                                   uint8_t node_id,
                                   bool *did_switch) {
    uint8_t best_ch = ctx->active_ch;
    float best_score = -1.0f;

    /* Hysteresis bonus keeps nodes stable on current channel unless it degrades */
    float stay_bonus = clampf(0.18f - 0.12f * switch_urgency, 0.02f, 0.20f);

    for (uint8_t c = 0; c < DG_MAX_CHANNELS; c++) {
        float sc = ctx->channels[c].health_score;
        if (c == ctx->active_ch) sc += stay_bonus;

        /* Deterministic micro tie-break so nodes separate smoothly on equal quality */
        uint32_t h = dg_hash_u32(((uint32_t)node_id << 8) ^ (sf_idx * 17U) ^ c);
        sc += (float)(h & 0xFFU) * 0.0001f;

        if (sc > best_score) {
            best_score = sc;
            best_ch    = c;
        }
    }

    if (did_switch) *did_switch = (best_ch != ctx->active_ch);
    return best_ch;
}

static uint8_t select_slot_deterministic(uint16_t occupied_bm,
                                         uint8_t preferred_slot,
                                         uint8_t node_id,
                                         uint32_t sf_idx,
                                         bool need_hop) {
    if (!need_hop && preferred_slot > 0 && preferred_slot < DG_MAX_SLOTS) {
        if ((occupied_bm & (uint16_t)(1U << preferred_slot)) == 0U ||
            (occupied_bm & (uint16_t)(1U << preferred_slot)) != 0U) {
            return preferred_slot;
        }
    }

    uint8_t slave_slots = (uint8_t)(DG_MAX_SLOTS - 1U);
    uint32_t h = dg_hash_u32((uint32_t)node_id * 2654435761UL ^ (sf_idx * 40503UL));
    uint8_t start = (uint8_t)(h % slave_slots);
    /* Pick a stride coprime to 11 (any 1..10 is coprime since 11 is prime) */
    uint8_t step = (uint8_t)(1U + ((h >> 8) % (slave_slots - 1U)));
    for (uint8_t i = 0; i < slave_slots; i++) {
        uint8_t cand = (uint8_t)(1U + ((start + (uint32_t)i * step) % slave_slots));
        if ((occupied_bm & (uint16_t)(1U << cand)) == 0U) {
            return cand;
        }
    }
    return (uint8_t)(1U + (node_id % slave_slots));
}

void dg_compute_schedule(dg_ctx_t *ctx,
                         const dg_telemetry_in_t *in,
                         dg_schedule_out_t *out) {
    if (ctx == NULL || in == NULL || out == NULL) return;
    memset(out, 0, sizeof(*out));

    /* Find worst-case peer drift & covariance for dynamic Guard Time */
    float max_drift_ppm = 0.0f;
    float max_offset_sigma = 0.0f;
    for (int i = 0; i < (int)DG_MAX_PEERS; i++) {
        if (!ctx->peers[i].active) continue;
        float d = fabsf(ctx->peers[i].x_drift_ppm);
        if (d > max_drift_ppm) max_drift_ppm = d;
        float sig = sqrtf(ctx->peers[i].p00);
        if (sig > max_offset_sigma) max_offset_sigma = sig;
    }
    ctx->stats.max_abs_drift_ppm = max_drift_ppm;

    /* Normalized feature vector for perceptron */
    float cur_snr = ctx->channels[ctx->active_ch].ewma_snr_db;
    float feat[DG_NUM_FEATURES];
    feat[0] = clampf((float)in->queue_depth / 12.0f, 0.0f, 1.0f);
    feat[1] = clampf((float)in->top_priority / 3.0f, 0.0f, 1.0f);
    feat[2] = clampf((cur_snr + 12.0f) / 22.0f, 0.0f, 1.0f);
    feat[3] = clampf((float)in->soc_percent / 100.0f, 0.0f, 1.0f);
    feat[4] = clampf((float)in->cluster_size / (float)DG_MAX_SLOTS, 0.0f, 1.0f);
    feat[5] = clampf((float)(in->collision_delta + in->crc_err_delta) / 4.0f, 0.0f, 1.0f);

    float raw_out[DG_NUM_OUTPUTS];
    for (uint32_t o = 0; o < DG_NUM_OUTPUTS; o++) {
        float acc = ctx->b[o];
        for (uint32_t f = 0; f < DG_NUM_FEATURES; f++) {
            acc += ctx->w[o][f] * feat[f];
        }
        raw_out[o] = tanhf_safe(acc);
        ctx->last_outputs[o] = raw_out[o];
    }
    memcpy(ctx->last_features, feat, sizeof(feat));

    /* Map outputs to radio parameters (with ECO hard limits) */
    float pwr_t = 0.5f * (raw_out[0] + 1.0f); /* [0..1] */
    int pwr = DG_TX_PWR_MIN_DBM + (int)lroundf(pwr_t * (float)(DG_TX_PWR_MAX_DBM - DG_TX_PWR_MIN_DBM));
    if (in->eco_mode == 1U && pwr > 12) pwr = 12;
    if (in->eco_mode >= 2U) pwr = DG_TX_PWR_MIN_DBM;

    float sf_t = 0.5f * (raw_out[1] + 1.0f);  /* [0..1] */
    int sf = DG_SF_MIN + (int)lroundf(sf_t * (float)(DG_SF_MAX - DG_SF_MIN));
    if (in->eco_mode >= 1U && sf > 9) sf = 9;

    /* Block 2 -> dynamic FDMA channel selection */
    float switch_urg = 0.5f * (raw_out[2] + 1.0f);
    bool did_switch = false;
    uint8_t ch = select_best_channel(ctx, switch_urg, in->superframe_idx, in->node_id, &did_switch);
    if (did_switch) {
        ctx->stats.channel_switches++;
        ctx->active_ch = ch;
    }

    /* Block 1 -> dynamic Guard Time = baseline + 3.6s * drift_ppm + 2*sigma + load bias */
    float sf_sec = 3.6f;
    float guard_bias_us = (raw_out[3] * 0.5f + 0.5f) * 6000.0f;
    float guard_us_f = 3000.0f + max_drift_ppm * sf_sec * 4.0f + 2.0f * max_offset_sigma + guard_bias_us;
    uint32_t guard_us = (uint32_t)clampf(guard_us_f, (float)DG_GUARD_MIN_US, (float)DG_GUARD_MAX_US);

    /* Collision-aware deterministic slot */
    bool need_hop = (in->collision_delta > 0U);
    uint8_t tx_slot = (in->current_slot == 0U)
                      ? 0U
                      : select_slot_deterministic(in->slot_bitmap, in->current_slot, in->node_id, in->superframe_idx, need_hop);
    ctx->active_slot = tx_slot;

    out->tx_slot          = tx_slot;
    out->channel_idx      = ch;
    out->freq_hz          = ctx->channels[ch].freq_hz;
    out->sf               = (uint8_t)clampf((float)sf, (float)DG_SF_MIN, (float)DG_SF_MAX);
    out->bw_idx           = 7U; /* 125 kHz */
    out->tx_power_dbm     = (int8_t)clampf((float)pwr, (float)DG_TX_PWR_MIN_DBM, (float)DG_TX_PWR_MAX_DBM);
    out->guard_time_us    = guard_us;
    out->rx_slot_mask     = (uint16_t)(in->slot_bitmap & (uint16_t)~(1U << tx_slot));
    out->expected_quality = ctx->channels[ch].health_score;
    out->used_rollback    = ctx->rolled_back;

    /* Append compact binary record to static ring buffer */
    dg_bin_log_t *lr = &ctx->log_ring[ctx->log_head];
    lr->ts_ms         = in->now_ms;
    lr->node_id       = in->node_id;
    lr->channel_idx   = ch;
    lr->sf            = out->sf;
    lr->tx_power_dbm  = out->tx_power_dbm;
    lr->rssi_dbm      = (int8_t)clampf(ctx->channels[ch].ewma_noise_dbm, -127.0f, 0.0f);
    lr->snr_q2        = (int8_t)clampf(cur_snr * 4.0f, -127.0f, 127.0f);
    lr->queue_depth   = in->queue_depth;
    lr->soc_percent   = in->soc_percent;
    lr->crc_err       = in->crc_err_delta;
    lr->collisions    = in->collision_delta;
    lr->drift_ppm_q10 = (int16_t)clampf(max_drift_ppm * 10.0f, -32767.0f, 32767.0f);
    lr->guard_ms_q10  = (uint16_t)(guard_us / 100U);
    lr->reward_q1000  = (uint16_t)clampf(32768.0f + ctx->ema_reward * 1000.0f, 0.0f, 65535.0f);

    ctx->log_head = (uint8_t)((ctx->log_head + 1U) % DG_LOG_RING_SIZE);
    if (ctx->log_count < DG_LOG_RING_SIZE) ctx->log_count++;

    ctx->stats.schedules_computed++;
    ctx->stats.last_guard_us = guard_us;
    ctx->stats.active_ch     = ch;
}

void dg_online_update(dg_ctx_t *ctx,
                      float pdr,
                      float norm_energy,
                      float norm_collisions,
                      float *out_reward) {
    if (ctx == NULL) return;

    pdr             = clampf(pdr, 0.0f, 1.0f);
    norm_energy     = clampf(norm_energy, 0.0f, 1.0f);
    norm_collisions = clampf(norm_collisions, 0.0f, 1.0f);

    /* Reward in [-1 .. +1]: maximize PDR, penalize energy & collisions */
    float reward = clampf(1.25f * pdr - 0.35f * norm_energy - 0.70f * norm_collisions - 0.25f, -1.0f, 1.0f);
    if (out_reward) *out_reward = reward;

    ctx->ema_reward = 0.85f * ctx->ema_reward + 0.15f * reward;
    float advantage = reward - ctx->ema_reward;

    /* Anomaly / severe degradation guard -> auto-rollback to Pi 5 base weights */
    if (ctx->ema_reward < DG_ROLLBACK_REWARD_THR) {
        ctx->bad_streak++;
        if (ctx->bad_streak >= DG_ROLLBACK_STREAK) {
            dg_reset_to_base(ctx);
            ctx->rolled_back = true;
            ctx->stats.rollbacks++;
            return;
        }
    } else {
        ctx->bad_streak = 0;
        ctx->rolled_back = false;
    }

    /* Clamped policy-gradient-style update (tiny LR prevents divergence) */
    for (uint32_t o = 0; o < DG_NUM_OUTPUTS; o++) {
        float y = ctx->last_outputs[o];
        float grad = (1.0f - y * y) * advantage * DG_ONLINE_LR;
        for (uint32_t f = 0; f < DG_NUM_FEATURES; f++) {
            ctx->w[o][f] = clampf(ctx->w[o][f] + grad * ctx->last_features[f], DG_W_MIN, DG_W_MAX);
        }
        ctx->b[o] = clampf(ctx->b[o] + grad, DG_W_MIN, DG_W_MAX);
    }

    ctx->stats.online_updates++;
}

void dg_get_stats(const dg_ctx_t *ctx, dg_stats_t *out) {
    if (ctx == NULL || out == NULL) return;
    *out = ctx->stats;
}
