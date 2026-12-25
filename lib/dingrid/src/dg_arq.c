/*
 * DinGrid — Link Metrics (RFC 6550 RPL ETX) & Adaptive Data Rate (LoRaWAN ADR)
 * Pure C99, zero heap allocation.
 */
#include "dingrid/dg_arq.h"
#include "dingrid/dg_scheduler.h"
#include <string.h>

static float arq_clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static float demod_floor_db(uint8_t sf, uint8_t bw_idx) {
    static const float base_floor[6] = { -7.5f, -10.0f, -12.5f, -15.0f, -17.5f, -20.0f };
    if (sf < 7U) sf = 7U;
    if (sf > 12U) sf = 12U;
    /* Wider bandwidth raises thermal noise floor by +3 dB per doubling */
    float bw_penalty = (bw_idx == 9U) ? 6.0f : ((bw_idx == 8U) ? 3.0f : 0.0f);
    return base_floor[sf - 7U] + bw_penalty;
}

void dg_link_init(dg_link_metric_t *m) {
    if (!m) return;
    memset(m, 0, sizeof(*m));
    m->ewma_pdr    = 0.95f;
    m->ewma_etx    = 1.05f;
    m->ewma_snr_db = 6.0f;
    m->ewma_rtt_ms = 110.0f;
}

void dg_link_record_tx(dg_link_metric_t *m, bool acked, uint8_t attempts,
                       float snr_db, float rtt_ms) {
    if (!m) return;
    if (attempts == 0U) attempts = 1U;
    m->tx_attempts += attempts;
    if (acked) m->tx_acked++;

    const float alpha = 0.20f;
    float obs_pdr = acked ? (1.0f / (float)attempts) : 0.0f;
    m->ewma_pdr = arq_clampf((1.0f - alpha) * m->ewma_pdr + alpha * obs_pdr, 0.05f, 1.0f);
    m->ewma_etx = arq_clampf(1.0f / m->ewma_pdr, 1.0f, 20.0f);
    if (acked) {
        m->ewma_snr_db = (1.0f - alpha) * m->ewma_snr_db + alpha * arq_clampf(snr_db, -22.0f, 15.0f);
        m->ewma_rtt_ms = (1.0f - alpha) * m->ewma_rtt_ms + alpha * arq_clampf(rtt_ms, 5.0f, 5000.0f);
    }
}

void dg_adr_select(const dg_link_metric_t *m,
                   uint8_t eco_mode,
                   bool bulk_mode,
                   float required_margin_db,
                   dg_mcs_t *out_mcs) {
    if (!out_mcs) return;
    float snr = m ? m->ewma_snr_db : 6.0f;
    float etx = m ? m->ewma_etx : 1.0f;
    if (required_margin_db < 2.0f) required_margin_db = 2.0f;

    /* Bulk mode prefers wider BW when SNR allows (e.g. Apollo 15 BW500) */
    uint8_t bw = (bulk_mode && snr >= 1.5f && etx < 1.5f) ? 9U
               : ((bulk_mode && snr >= -2.0f) ? 8U : 7U);
    uint8_t cr = (etx > 2.0f) ? 6U : 5U; /* step CR to 4/6 under heavy loss */

    /* Pick lowest SF that meets required demod margin */
    uint8_t sf = 12U;
    uint8_t sf_cap = (eco_mode >= 2U) ? 9U : 12U;
    for (uint8_t s = 7U; s <= sf_cap; s++) {
        if ((snr - demod_floor_db(s, bw)) >= required_margin_db) {
            sf = s;
            break;
        }
    }
    if (sf > sf_cap) sf = sf_cap;

    /* Pick lowest TX power keeping target margin (saves PA current dramatically) */
    float cur_margin = snr - demod_floor_db(sf, bw);
    int pwr = 10;
    if (cur_margin > required_margin_db + 8.0f)      pwr = 2;
    else if (cur_margin > required_margin_db + 5.0f) pwr = 5;
    else if (cur_margin > required_margin_db + 2.0f) pwr = 8;
    else if (cur_margin > required_margin_db)        pwr = 10;
    else                                             pwr = 14;

    if (eco_mode >= 2U && pwr > 6) pwr = 6;
    else if (eco_mode == 1U && pwr > 12) pwr = 12;

    out_mcs->sf            = sf;
    out_mcs->bw_idx        = bw;
    out_mcs->cr_idx        = cr;
    out_mcs->tx_power_dbm  = (int8_t)pwr;
    out_mcs->snr_margin_db = cur_margin;
}

uint32_t dg_arq_backoff_ms(uint8_t retry_idx, uint8_t node_id, uint32_t superframe_idx) {
    if (retry_idx > 6U) retry_idx = 6U;
    uint32_t base = 40U << retry_idx; /* 40, 80, 160, 320, 640, 1280, 2560 ms */
    uint32_t h = dg_hash_u32(((uint32_t)node_id << 8) ^ (superframe_idx * 31U) ^ retry_idx);
    return base + (h % (base / 2U + 1U));
}
