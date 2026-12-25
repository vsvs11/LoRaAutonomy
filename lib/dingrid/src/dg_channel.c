/*
 * DinGrid — Block 2: EWMA + 2-State Markov Channel Estimator
 * Pure C99, zero heap allocation.
 */
#include "dingrid/dg_channel.h"
#include "dingrid/dg_scheduler.h"
#include <string.h>

static float ch_clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

void dg_channel_init(dg_channel_est_t channels[DG_MAX_CHANNELS],
                     const uint32_t freqs_hz[DG_MAX_CHANNELS]) {
    if (channels == NULL) return;
    static const uint32_t def_freqs[DG_MAX_CHANNELS] = {
        DG_CH0_FREQ_HZ, DG_CH1_FREQ_HZ, DG_CH2_FREQ_HZ, DG_CH3_FREQ_HZ
    };
    const uint32_t *src = (freqs_hz != NULL) ? freqs_hz : def_freqs;

    memset(channels, 0, sizeof(dg_channel_est_t) * DG_MAX_CHANNELS);
    for (uint32_t c = 0; c < DG_MAX_CHANNELS; c++) {
        channels[c].freq_hz         = src[c];
        channels[c].ewma_noise_dbm  = -112.0f;
        channels[c].ewma_snr_db     = 8.0f;
        channels[c].ewma_err_rate   = 0.0f;
        channels[c].p_clean_to_busy = 0.08f;
        channels[c].p_busy_to_clean = 0.25f;
        channels[c].p_busy          = 0.10f;
        channels[c].health_score    = 0.90f;
    }
}

void dg_channel_update(dg_channel_est_t channels[DG_MAX_CHANNELS],
                       uint8_t ch_idx,
                       float rssi_or_noise_dbm,
                       float snr_db,
                       bool crc_ok) {
    if (channels == NULL || ch_idx >= DG_MAX_CHANNELS) return;
    dg_channel_est_t *ch = &channels[ch_idx];
    const float alpha = 0.22f;

    if (crc_ok) {
        ch->rx_ok++;
        ch->ewma_snr_db   = (1.0f - alpha) * ch->ewma_snr_db   + alpha * ch_clampf(snr_db, -20.0f, 15.0f);
        ch->ewma_err_rate = (1.0f - alpha) * ch->ewma_err_rate;
        /* Gradually relax noise floor estimate downward on clean receptions */
        ch->ewma_noise_dbm = (1.0f - 0.08f) * ch->ewma_noise_dbm + 0.08f * (-114.0f);
    } else {
        ch->rx_err++;
        ch->ewma_noise_dbm = (1.0f - alpha) * ch->ewma_noise_dbm + alpha * ch_clampf(rssi_or_noise_dbm, -130.0f, -40.0f);
        ch->ewma_snr_db    = (1.0f - alpha) * ch->ewma_snr_db    + alpha * ch_clampf(snr_db, -20.0f, 15.0f);
        ch->ewma_err_rate  = (1.0f - alpha) * ch->ewma_err_rate  + alpha * 1.0f;
    }

    float p_pred = ch->p_busy * (1.0f - ch->p_busy_to_clean) +
                   (1.0f - ch->p_busy) * ch->p_clean_to_busy;

    bool obs_busy = (!crc_ok) || (snr_db < -2.0f) || (ch->ewma_noise_dbm > -92.0f);
    float lik_busy  = obs_busy ? 0.85f : 0.15f;
    float lik_clean = obs_busy ? 0.20f : 0.88f;

    float num = p_pred * lik_busy;
    float den = num + (1.0f - p_pred) * lik_clean;
    ch->p_busy = ch_clampf((den > 1e-6f) ? (num / den) : p_pred, 0.01f, 0.99f);

    float snr_norm   = ch_clampf((ch->ewma_snr_db + 12.0f) / 22.0f, 0.0f, 1.0f);
    float noise_norm = ch_clampf((-80.0f - ch->ewma_noise_dbm) / 40.0f, 0.0f, 1.0f);
    float clean_prob = 1.0f - ch->p_busy;
    ch->health_score = ch_clampf(0.45f * clean_prob + 0.35f * snr_norm + 0.20f * noise_norm, 0.0f, 1.0f);
}

uint8_t dg_channel_select(const dg_channel_est_t channels[DG_MAX_CHANNELS],
                          uint8_t current_ch,
                          float switch_urgency,
                          uint8_t node_id,
                          uint32_t superframe_idx,
                          bool *out_switched) {
    if (channels == NULL) {
        if (out_switched) *out_switched = false;
        return 0;
    }
    if (current_ch >= DG_MAX_CHANNELS) current_ch = 0;

    uint8_t best_ch = current_ch;
    float best_score = -1.0f;
    float stay_bonus = ch_clampf(0.18f - 0.12f * switch_urgency, 0.02f, 0.20f);

    for (uint8_t c = 0; c < DG_MAX_CHANNELS; c++) {
        float sc = channels[c].health_score;
        if (c == current_ch) sc += stay_bonus;

        uint32_t h = dg_hash_u32(((uint32_t)node_id << 8) ^ (superframe_idx * 17U) ^ c);
        sc += (float)(h & 0xFFU) * 0.0001f;

        if (sc > best_score) {
            best_score = sc;
            best_ch    = c;
        }
    }

    if (out_switched) *out_switched = (best_ch != current_ch);
    return best_ch;
}
