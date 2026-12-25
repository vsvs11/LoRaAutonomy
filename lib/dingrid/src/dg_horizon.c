/*
 * DinGrid — Predictive Lookahead Action Table & Subframe Calculator
 * Pure C99, zero heap allocation.
 */
#include "dingrid/dg_horizon.h"
#include "dingrid/dg_scheduler.h"
#include <math.h>
#include <string.h>

static uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

/* Exact Semtech SX127x LoRa Time-on-Air formula (CR=4/5, preamble=8, CRC=ON, explicit hdr) */
uint32_t dg_calc_toa_us(uint8_t sf, uint32_t bw_hz, uint8_t payload_bytes) {
    if (sf < 7U) sf = 7U;
    if (sf > 12U) sf = 12U;
    if (bw_hz == 0U) bw_hz = 125000U;

    float t_sym_us = (float)(1UL << sf) * 1e6f / (float)bw_hz;
    float t_preamble_us = (8.0f + 4.25f) * t_sym_us;

    int de = (sf >= 11U && bw_hz <= 125000U) ? 1 : 0;
    float num = (float)(8 * (int)payload_bytes - 4 * (int)sf + 28 + 16);
    float den = (float)(4 * ((int)sf - 2 * de));
    int n_ceil = 0;
    if (num > 0.0f && den > 0.0f) {
        n_ceil = (int)ceilf(num / den);
    }
    int payload_sym = 8 + n_ceil * 5; /* CR=4/5 -> factor 5 */
    float t_payload_us = (float)payload_sym * t_sym_us;

    return (uint32_t)(t_preamble_us + t_payload_us + 0.5f);
}

/* Partition usable slot air time into non-standard subframes */
uint8_t dg_calc_subframes(uint32_t slot_us,
                          uint32_t guard_us,
                          uint32_t toa_us,
                          uint8_t queue_depth,
                          uint32_t *out_subframe_dur_us) {
    if (guard_us >= slot_us / 2U) guard_us = slot_us / 2U;
    uint32_t usable_us = slot_us - guard_us;
    uint32_t min_sf_us = toa_us + 2500U; /* LoRa ToA + 2.5 ms turnaround */
    if (min_sf_us == 0U) min_sf_us = 10000U;

    uint32_t max_fit = usable_us / min_sf_us;
    max_fit = clamp_u32(max_fit, 1U, DG_MAX_SUBFRAMES);

    uint32_t wanted = (queue_depth > 0U) ? (uint32_t)queue_depth : 1U;
    uint8_t cnt = (uint8_t)((wanted < max_fit) ? wanted : max_fit);
    if (cnt < 1U) cnt = 1U;

    if (out_subframe_dur_us) {
        *out_subframe_dur_us = usable_us / (uint32_t)cnt;
    }
    return cnt;
}

static int find_or_add_node(dg_action_table_t *tbl, uint8_t node_id) {
    for (uint8_t i = 0; i < tbl->node_count; i++) {
        if (tbl->node_ids[i] == node_id) return (int)i;
    }
    if (tbl->node_count < DG_MAX_TRACKED_NODES) {
        int idx = (int)tbl->node_count++;
        tbl->node_ids[idx] = node_id;
        return idx;
    }
    /* Evict oldest non-self slot */
    int victim = -1;
    uint32_t oldest_ts = 0xFFFFFFFFUL;
    for (uint8_t i = 0; i < DG_MAX_TRACKED_NODES; i++) {
        if (tbl->node_ids[i] == tbl->self_node_id) continue;
        uint32_t ts = tbl->grid[0][i].last_seen_ms;
        if (ts < oldest_ts) {
            oldest_ts = ts;
            victim = (int)i;
        }
    }
    if (victim >= 0) {
        tbl->node_ids[victim] = node_id;
        for (uint8_t h = 0; h < DG_HORIZON_SF; h++) {
            memset(&tbl->grid[h][victim], 0, sizeof(dg_action_entry_t));
        }
    }
    return victim;
}

void dg_horizon_init(dg_action_table_t *tbl, uint8_t self_node_id) {
    if (!tbl) return;
    memset(tbl, 0, sizeof(*tbl));
    tbl->self_node_id = self_node_id;
    (void)find_or_add_node(tbl, self_node_id);
}

void dg_horizon_pack_self_meta(const dg_schedule_out_t *sched,
                               uint8_t node_id,
                               uint32_t superframe_idx,
                               uint8_t queue_depth,
                               uint8_t event_flags,
                               float drift_ppm,
                               uint32_t bw_hz,
                               uint8_t payload_bytes,
                               dg_meta_t *out_meta) {
    if (!sched || !out_meta) return;
    uint32_t toa = dg_calc_toa_us(sched->sf, bw_hz, payload_bytes);
    uint8_t sub_cnt = dg_calc_subframes(DG_SLOT_BASE_US, sched->guard_time_us, toa, queue_depth, NULL);
    uint8_t sub_mask = (sub_cnt >= 8U) ? 0xFFU : (uint8_t)((1U << sub_cnt) - 1U);
    if (sched->sf < 7U || sched->sf > 12U) {
        out_meta->planned_ch_sf = (uint8_t)(sched->channel_idx & 0x03U);
    } else {
        out_meta->planned_ch_sf = (uint8_t)((sched->channel_idx & 0x03U) | (((sched->sf - 7U) & 0x3FU) << 2));
    }
    out_meta->node_id         = node_id;
    out_meta->base_sf_mod     = (uint8_t)(superframe_idx & 0xFFU);
    out_meta->planned_slot    = sched->tx_slot;
    out_meta->planned_pwr_dbm = sched->tx_power_dbm;
    out_meta->subframe_cnt    = sub_cnt;
    out_meta->subframe_mask   = sub_mask;
    out_meta->event_flags     = event_flags;
    float d_clamped = (drift_ppm > 250.0f) ? 250.0f : ((drift_ppm < -250.0f) ? -250.0f : drift_ppm);
    out_meta->drift_ppm_q10   = (int16_t)(d_clamped * 10.0f);
}

void dg_horizon_ingest_meta(dg_action_table_t *tbl,
                            const dg_meta_t *meta,
                            uint32_t current_sf,
                            uint32_t now_ms,
                            uint32_t bw_hz,
                            uint32_t guard_us,
                            uint8_t payload_bytes) {
    if (!tbl || !meta || meta->node_id == 0U) return;
    if (current_sf > tbl->base_superframe) {
        dg_horizon_advance(tbl, current_sf);
    }
    int idx = find_or_add_node(tbl, meta->node_id);
    if (idx < 0) return;

    uint8_t ch = (uint8_t)(meta->planned_ch_sf & 0x03U);
    uint8_t sf = (uint8_t)(7U + ((meta->planned_ch_sf >> 2) & 0x3FU));
    if (sf > 12U) sf = 7U;
    uint32_t toa_us = dg_calc_toa_us(sf, bw_hz, payload_bytes);
    uint32_t sub_dur_us = 0U;
    uint8_t sub_cnt = (meta->subframe_cnt >= 1U && meta->subframe_cnt <= DG_MAX_SUBFRAMES)
                      ? meta->subframe_cnt
                      : dg_calc_subframes(DG_SLOT_BASE_US, guard_us, toa_us, 1U, &sub_dur_us);
    if (sub_dur_us == 0U) {
        uint32_t usable = (DG_SLOT_BASE_US > guard_us) ? (DG_SLOT_BASE_US - guard_us) : (DG_SLOT_BASE_US / 2U);
        sub_dur_us = usable / (uint32_t)sub_cnt;
    }

    float drift_ppm = (float)meta->drift_ppm_q10 * 0.1f;
    float sf_sec = (float)(DG_SLOT_BASE_US * DG_MAX_SLOTS) * 1e-6f;

    /* Project node's action across ALL H future superframes */
    for (uint8_t h = 0; h < DG_HORIZON_SF; h++) {
        dg_action_entry_t *e = &tbl->grid[h][idx];
        e->valid           = true;
        e->node_id         = meta->node_id;
        e->tx_slot         = meta->planned_slot;
        /* If CH_SWITCH is signaled, project the new channel from h>=1 */
        e->channel_idx     = ((meta->event_flags & DG_EVT_CH_SWITCH) && h >= 1U)
                             ? (uint8_t)((ch + 1U) % DG_MAX_CHANNELS) : ch;
        e->sf              = sf;
        e->tx_power_dbm    = meta->planned_pwr_dbm;
        e->subframe_cnt    = sub_cnt;
        e->subframe_mask   = (meta->subframe_mask != 0U) ? meta->subframe_mask : 0x01U;
        e->event_flags     = meta->event_flags;
        e->subframe_dur_us = sub_dur_us;
        e->slot_toa_us     = toa_us;
        e->pred_offset_us  = (int32_t)(drift_ppm * sf_sec * (float)h);
        e->last_seen_ms    = now_ms;
    }
    tbl->meta_updates++;
}

void dg_horizon_advance(dg_action_table_t *tbl, uint32_t new_base_sf) {
    if (!tbl || new_base_sf <= tbl->base_superframe) return;
    uint32_t delta = new_base_sf - tbl->base_superframe;
    if (delta >= DG_HORIZON_SF) {
        memset(tbl->grid, 0, sizeof(tbl->grid));
    } else {
        for (uint32_t h = 0; h + delta < DG_HORIZON_SF; h++) {
            memcpy(tbl->grid[h], tbl->grid[h + delta], sizeof(tbl->grid[0]));
        }
        for (uint32_t h = DG_HORIZON_SF - delta; h < DG_HORIZON_SF; h++) {
            memset(tbl->grid[h], 0, sizeof(tbl->grid[0]));
        }
    }
    tbl->base_superframe = new_base_sf;
}

bool dg_horizon_check_conflict(const dg_action_table_t *tbl,
                               uint8_t h,
                               uint8_t self_id,
                               uint8_t ch,
                               uint8_t slot,
                               uint8_t subframe_mask,
                               uint8_t *out_conflict_node_id) {
    if (!tbl || h >= DG_HORIZON_SF) return false;
    for (uint8_t i = 0; i < tbl->node_count; i++) {
        const dg_action_entry_t *e = &tbl->grid[h][i];
        if (!e->valid || e->node_id == self_id) continue;
        if (e->event_flags & DG_EVT_GNSS_SYNC) continue; /* Peer RF paused */
        if (e->channel_idx == ch && e->tx_slot == slot && (e->subframe_mask & subframe_mask) != 0U) {
            if (out_conflict_node_id) *out_conflict_node_id = e->node_id;
            return true;
        }
    }
    return false;
}

bool dg_horizon_resolve_self(dg_action_table_t *tbl,
                             uint8_t h,
                             uint8_t self_id,
                             dg_schedule_out_t *io_sched,
                             uint8_t *io_subframe_mask,
                             uint8_t *out_event_flags) {
    if (!tbl || !io_sched || !io_subframe_mask || h >= DG_HORIZON_SF) return false;
    uint8_t conflict_id = 0U;
    if (!dg_horizon_check_conflict(tbl, h, self_id, io_sched->channel_idx,
                                   io_sched->tx_slot, *io_subframe_mask, &conflict_id)) {
        return false;
    }

    /* Deterministic priority: higher node_id keeps its predicted slot/subframe */
    if (self_id > conflict_id) {
        return false;
    }

    /* Strategy 1: try free subframe inside the same slot */
    for (uint8_t k = 0; k < DG_MAX_SUBFRAMES; k++) {
        uint8_t cand_mask = (uint8_t)(1U << k);
        if (!dg_horizon_check_conflict(tbl, h, self_id, io_sched->channel_idx,
                                       io_sched->tx_slot, cand_mask, NULL)) {
            *io_subframe_mask = cand_mask;
            if (out_event_flags) *out_event_flags |= DG_EVT_SLOT_HOP;
            tbl->conflicts_prevented++;
            return true;
        }
    }

    /* Strategy 2: hop to a conflict-free slot on same channel */
    uint16_t occ_bm = 0x0001U;
    for (uint8_t i = 0; i < tbl->node_count; i++) {
        const dg_action_entry_t *e = &tbl->grid[h][i];
        if (e->valid && e->channel_idx == io_sched->channel_idx && e->tx_slot < DG_MAX_SLOTS) {
            occ_bm |= (uint16_t)(1U << e->tx_slot);
        }
    }
    uint8_t new_slot = dg_scheduler_pick_slot(occ_bm, io_sched->tx_slot, self_id,
                                              tbl->base_superframe + h, true);
    io_sched->tx_slot = new_slot;
    if (out_event_flags) *out_event_flags |= DG_EVT_SLOT_HOP;
    tbl->conflicts_prevented++;
    return true;
}

/* --------------------------------------------------------------------------
 * Multi-Channel Spatial-TDMA Graph-Coloring Scheduler
 * -------------------------------------------------------------------------- */
static int graph_find_node(const dg_graph_t *g, uint8_t id) {
    for (uint8_t i = 0; i < g->node_count; i++) {
        if (g->node_ids[i] == id) return (int)i;
    }
    return -1;
}

static int graph_find_or_add(dg_graph_t *g, uint8_t id) {
    int idx = graph_find_node(g, id);
    if (idx >= 0) return idx;
    if (g->node_count >= DG_MAX_TRACKED_NODES) return -1;
    idx = (int)g->node_count++;
    g->node_ids[idx] = id;
    return idx;
}

void dg_graph_init(dg_graph_t *g) {
    if (!g) return;
    memset(g, 0, sizeof(*g));
    for (uint8_t i = 0; i < DG_MAX_TRACKED_NODES; i++) {
        for (uint8_t j = 0; j < DG_MAX_TRACKED_NODES; j++) {
            g->rssi_dbm[i][j] = -127;
        }
    }
}

void dg_graph_set_edge(dg_graph_t *g, uint8_t u_id, uint8_t v_id, int8_t rssi_dbm) {
    if (!g || u_id == v_id) return;
    int iu = graph_find_or_add(g, u_id);
    int iv = graph_find_or_add(g, v_id);
    if (iu < 0 || iv < 0) return;

    g->rssi_dbm[iu][iv] = rssi_dbm;
    g->rssi_dbm[iv][iu] = rssi_dbm;
    if (rssi_dbm > DG_INTERF_THRESHOLD_DBM) {
        g->adj_mask[iu] |= (uint16_t)(1U << iv);
        g->adj_mask[iv] |= (uint16_t)(1U << iu);
    } else {
        g->adj_mask[iu] &= (uint16_t)(~(1U << iv));
        g->adj_mask[iv] &= (uint16_t)(~(1U << iu));
    }
}

static bool has_edge_rssi(const dg_graph_t *g, int iu, int iv, int8_t *out_rssi) {
    if (iu < 0 || iv < 0) return false;
    if (out_rssi) *out_rssi = g->rssi_dbm[iu][iv];
    return (g->adj_mask[iu] & (uint16_t)(1U << iv)) != 0U;
}

bool dg_graph_can_reuse_freq(const dg_graph_t *g,
                             uint8_t tx_a, uint8_t rx_a, uint8_t ch_a,
                             uint8_t tx_b, uint8_t rx_b, uint8_t ch_b) {
    if (!g) return false;
    /* 1. Half-duplex: no node may participate in two links in the same time-slot */
    if (tx_a == tx_b || tx_a == rx_b || rx_a == tx_b || rx_a == rx_b) {
        return false;
    }

    int ita = graph_find_node(g, tx_a);
    int ira = graph_find_node(g, rx_a);
    int itb = graph_find_node(g, tx_b);
    int irb = graph_find_node(g, rx_b);

    int8_t r_ab = -127, r_ba = -127;
    bool interf_ab = has_edge_rssi(g, ita, irb, &r_ab);
    bool interf_ba = has_edge_rssi(g, itb, ira, &r_ba);

    if (ch_a == ch_b) {
        /* 2. Same frequency (spatial reuse): neither TX may interfere with the other RX */
        return (!interf_ab && !interf_ba);
    }

    /* 3. Different frequencies: allowed unless strong adjacent-channel desense */
    int ch_diff = (ch_a > ch_b) ? (int)(ch_a - ch_b) : (int)(ch_b - ch_a);
    if (ch_diff == 1) {
        if (r_ab > DG_ACR_DESENSE_DBM || r_ba > DG_ACR_DESENSE_DBM) {
            return false;
        }
    }
    return true;
}

static uint8_t node_degree(const dg_graph_t *g, uint8_t id) {
    int idx = graph_find_node(g, id);
    if (idx < 0) return 0U;
    uint16_t m = g->adj_mask[idx];
    uint8_t d = 0U;
    while (m) { d += (uint8_t)(m & 1U); m >>= 1; }
    return d;
}

uint8_t dg_horizon_schedule_links(const dg_graph_t *g,
                                  const dg_link_req_t *reqs,
                                  uint8_t num_reqs,
                                  uint8_t max_slots,
                                  uint8_t num_channels,
                                  dg_link_assign_t *out_assigns) {
    if (!g || !reqs || !out_assigns || num_reqs == 0U ||
        max_slots == 0U || num_channels == 0U || num_reqs > DG_MAX_TRACKED_NODES) {
        return 0U;
    }
    if (num_channels > DG_MAX_CHANNELS) num_channels = DG_MAX_CHANNELS;

    /* Deterministic priority ordering: highest priority, then lowest combined degree
     * so non-interfering peripheral pairs pack onto f0 first (like A->E, F->D) and
     * high-degree hubs (like C->B) cleanly spill onto f1 inside the SAME time-slot. */
    uint8_t order[DG_MAX_TRACKED_NODES];
    for (uint8_t i = 0; i < num_reqs; i++) order[i] = i;
    for (uint8_t i = 0; i < num_reqs; i++) {
        for (uint8_t j = (uint8_t)(i + 1U); j < num_reqs; j++) {
            const dg_link_req_t *ri = &reqs[order[i]];
            const dg_link_req_t *rj = &reqs[order[j]];
            uint8_t di = (uint8_t)(node_degree(g, ri->tx_id) + node_degree(g, ri->rx_id));
            uint8_t dj = (uint8_t)(node_degree(g, rj->tx_id) + node_degree(g, rj->rx_id));
            bool swap = (rj->priority > ri->priority) ||
                        (rj->priority == ri->priority && dj < di) ||
                        (rj->priority == ri->priority && dj == di && rj->tx_id < ri->tx_id);
            if (swap) {
                uint8_t tmp = order[i];
                order[i] = order[j];
                order[j] = tmp;
            }
        }
    }

    bool assigned[DG_MAX_TRACKED_NODES];
    memset(assigned, 0, sizeof(assigned));
    uint8_t slots_used = 0U;

    for (uint8_t oi = 0; oi < num_reqs; oi++) {
        uint8_t idx = order[oi];
        const dg_link_req_t *rq = &reqs[idx];
        bool placed = false;

        for (uint8_t sl = 0; sl < max_slots && !placed; sl++) {
            for (uint8_t co = 0; co < num_channels && !placed; co++) {
                uint8_t ch = (uint8_t)((rq->pref_ch + co) % num_channels);
                bool ok = true;
                for (uint8_t pi = 0; pi < num_reqs; pi++) {
                    if (!assigned[pi]) continue;
                    const dg_link_assign_t *pa = &out_assigns[pi];
                    if (pa->slot != sl) continue;
                    if (!dg_graph_can_reuse_freq(g, rq->tx_id, rq->rx_id, ch,
                                                 pa->tx_id, pa->rx_id, pa->channel_idx)) {
                        ok = false;
                        break;
                    }
                }
                if (ok) {
                    out_assigns[idx].tx_id       = rq->tx_id;
                    out_assigns[idx].rx_id       = rq->rx_id;
                    out_assigns[idx].slot        = sl;
                    out_assigns[idx].channel_idx = ch;
                    assigned[idx] = true;
                    if ((uint8_t)(sl + 1U) > slots_used) slots_used = (uint8_t)(sl + 1U);
                    placed = true;
                }
            }
        }
        if (!placed) return 0U;
    }
    return slots_used;
}
