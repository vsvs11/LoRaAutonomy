/*
 * DinGrid — Block 1: 2-state Kalman Filter [offset_us, drift_ppm]
 * Pure C99, zero heap allocation.
 */
#include "dingrid/dg_kalman.h"
#include "dingrid/dg_weights.h"
#include <math.h>
#include <string.h>

static float kf_clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

void dg_kalman_init(dg_kalman_peer_t peers[DG_MAX_PEERS]) {
    if (peers == NULL) return;
    memset(peers, 0, sizeof(dg_kalman_peer_t) * DG_MAX_PEERS);
}

static dg_kalman_peer_t *find_or_alloc_peer(dg_kalman_peer_t peers[DG_MAX_PEERS],
                                            uint8_t peer_id,
                                            uint32_t now_ms) {
    int free_idx = -1;
    int oldest_idx = 0;
    uint32_t oldest_age = 0;

    for (int i = 0; i < (int)DG_MAX_PEERS; i++) {
        if (peers[i].active && peers[i].node_id == peer_id) {
            return &peers[i];
        }
        if (!peers[i].active && free_idx < 0) {
            free_idx = i;
        }
        uint32_t age = now_ms - peers[i].last_update_ms;
        if (age >= oldest_age) {
            oldest_age = age;
            oldest_idx = i;
        }
    }

    int idx = (free_idx >= 0) ? free_idx : oldest_idx;
    dg_kalman_peer_t *p = &peers[idx];
    memset(p, 0, sizeof(*p));
    p->active         = true;
    p->node_id        = peer_id;
    p->p00            = 500.0f;
    p->p11            = 50.0f;
    p->last_update_ms = now_ms;
    return p;
}

void dg_kalman_update(dg_kalman_peer_t peers[DG_MAX_PEERS],
                      uint8_t self_id,
                      uint8_t peer_id,
                      float offset_meas_us,
                      uint32_t now_ms) {
    if (peers == NULL || peer_id == 0 || peer_id == self_id) return;

    dg_kalman_peer_t *p = find_or_alloc_peer(peers, peer_id, now_ms);
    if (p->samples == 0) {
        p->x_offset_us    = kf_clampf(offset_meas_us, -50000.0f, 50000.0f);
        p->x_drift_ppm    = 0.0f;
        p->last_update_ms = now_ms;
        p->samples        = 1;
        return;
    }

    float dt_s = (float)(now_ms - p->last_update_ms) * 0.001f;
    if (dt_s < 0.05f) dt_s = 0.05f;
    if (dt_s > 60.0f) dt_s = 60.0f;
    p->last_update_ms = now_ms;

    /* Prediction: offset += drift_ppm * dt_s (1 ppm * 1 s = 1 us) */
    float x0 = p->x_offset_us + p->x_drift_ppm * dt_s;
    float x1 = p->x_drift_ppm;

    float p00 = p->p00 + dt_s * (p->p10 + p->p01) + dt_s * dt_s * p->p11 + DG_KF_Q_OFFSET;
    float p01 = p->p01 + dt_s * p->p11;
    float p10 = p->p10 + dt_s * p->p11;
    float p11 = p->p11 + DG_KF_Q_DRIFT;

    /* Measurement update with innovation outlier gating */
    float z = kf_clampf(offset_meas_us, -50000.0f, 50000.0f);
    float y = z - x0;
    float s = p00 + DG_KF_R_MEAS;
    /* Reject extreme single-sample timing spikes (> 6 sigma after warmup) */
    if (p->samples > 8 && fabsf(y) > 6.0f * sqrtf(s)) {
        return;
    }

    float k0 = p00 / s;
    float k1 = p10 / s;

    p->x_offset_us = kf_clampf(x0 + k0 * y, -50000.0f, 50000.0f);
    p->x_drift_ppm = kf_clampf(x1 + k1 * y, -250.0f, 250.0f);

    p->p00 = (1.0f - k0) * p00;
    p->p01 = (1.0f - k0) * p01;
    p->p10 = p10 - k1 * p00;
    p->p11 = p11 - k1 * p01;
    if (p->p00 < 1.0f)  p->p00 = 1.0f;
    if (p->p11 < 0.01f) p->p11 = 0.01f;

    if (p->samples < 65535U) p->samples++;
}

void dg_kalman_worst_case(const dg_kalman_peer_t peers[DG_MAX_PEERS],
                          float *out_max_abs_drift_ppm,
                          float *out_max_offset_sigma_us) {
    float max_drift = 0.0f;
    float max_sigma = 0.0f;

    if (peers != NULL) {
        for (int i = 0; i < (int)DG_MAX_PEERS; i++) {
            if (!peers[i].active) continue;
            float d = fabsf(peers[i].x_drift_ppm);
            if (d > max_drift) max_drift = d;
            float sig = sqrtf(peers[i].p00);
            if (sig > max_sigma) max_sigma = sig;
        }
    }

    if (out_max_abs_drift_ppm)   *out_max_abs_drift_ppm   = max_drift;
    if (out_max_offset_sigma_us) *out_max_offset_sigma_us = max_sigma;
}

uint32_t dg_kalman_guard_time_us(const dg_kalman_peer_t peers[DG_MAX_PEERS],
                                 float superframe_sec,
                                 float bias_us) {
    float max_drift = 0.0f;
    float max_sigma = 0.0f;
    dg_kalman_worst_case(peers, &max_drift, &max_sigma);

    float guard = 3000.0f + max_drift * superframe_sec * 4.0f + 2.0f * max_sigma + bias_us;
    guard = kf_clampf(guard, (float)DG_GUARD_MIN_US, (float)DG_GUARD_MAX_US);
    return (uint32_t)guard;
}
