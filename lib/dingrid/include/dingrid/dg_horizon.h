/*
 * DinGrid — Predictive Lookahead Action Table & Subframe Calculator
 * Pure C99, zero heap allocation.
 *
 * Exchanges compact piggybacked metadata (dg_meta_t, 10 bytes packed) alongside
 * regular LoRa payloads so every node maintains a deterministic horizon table
 * predicting every neighbor's (and its own) actions H superframes ahead,
 * computes non-standard per-frequency subframes mathematically from ToA/guard,
 * and resolves collisions BEFORE transmission occurs.
 */
#ifndef DG_HORIZON_H
#define DG_HORIZON_H

#include "dg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DG_HORIZON_SF           4U      /* Lookahead depth in superframes */
#define DG_MAX_TRACKED_NODES    16U     /* Self + up to 15 neighbors */
#define DG_MAX_SUBFRAMES        8U      /* Max subframes per slot */
#define DG_SLOT_BASE_US         300000U /* Base slot duration (300 ms) */

/* Piggybacked network event flags (carried inside normal packet metadata) */
#define DG_EVT_NONE             0x00U
#define DG_EVT_BULK_BURST       (1U << 0) /* Multi-chunk transfer (e.g., Apollo 15) */
#define DG_EVT_CH_SWITCH        (1U << 1) /* Planned channel hop */
#define DG_EVT_GNSS_SYNC        (1U << 2) /* Node entering GNSS/1PPS lease (RF pause) */
#define DG_EVT_LOW_BAT          (1U << 3) /* ECO power-save/critical transition */
#define DG_EVT_SLOT_HOP         (1U << 4) /* Pre-emptive collision-avoidance hop */

/* Compact 10-byte packed metadata piggybacked on regular mesh frames */
typedef struct __attribute__((packed)) {
    uint8_t  node_id;
    uint8_t  base_sf_mod;       /* superframe_idx & 0xFF */
    uint8_t  planned_slot;      /* 0..DG_MAX_SLOTS-1 */
    uint8_t  planned_ch_sf;     /* low 2 bits = ch (0..3), high 6 bits = sf-7 (0..5) */
    int8_t   planned_pwr_dbm;   /* 2..17 dBm */
    uint8_t  subframe_cnt;      /* Mathematically derived subframes in slot (1..8) */
    uint8_t  subframe_mask;     /* Bitmask of intended subframes (bit k = subframe k) */
    uint8_t  event_flags;       /* DG_EVT_* bitmask */
    int16_t  drift_ppm_q10;     /* Predicted drift * 10 */
} dg_meta_t;

/* Single predicted action entry for (node, future superframe k) */
typedef struct {
    bool     valid;
    uint8_t  node_id;
    uint8_t  tx_slot;
    uint8_t  channel_idx;
    uint8_t  sf;
    int8_t   tx_power_dbm;
    uint8_t  subframe_cnt;
    uint8_t  subframe_mask;
    uint8_t  event_flags;
    uint32_t subframe_dur_us;   /* Computed: (slot_us - guard_us) / subframe_cnt */
    uint32_t slot_toa_us;       /* Exact LoRa ToA estimate for payload+SF+BW */
    int32_t  pred_offset_us;    /* Kalman-predicted clock offset at future SF */
    uint32_t last_seen_ms;
} dg_action_entry_t;

/* Complete static horizon action table: [horizon_offset 0..H-1][node_idx] */
typedef struct {
    uint32_t          base_superframe;
    uint8_t           self_node_id;
    uint8_t           node_count;
    uint8_t           node_ids[DG_MAX_TRACKED_NODES];
    dg_action_entry_t grid[DG_HORIZON_SF][DG_MAX_TRACKED_NODES];
    uint32_t          conflicts_prevented;
    uint32_t          meta_updates;
} dg_action_table_t;

/* Compute exact LoRa Time-on-Air (microseconds) for explicit header, CR=4/5 */
uint32_t dg_calc_toa_us(uint8_t sf, uint32_t bw_hz, uint8_t payload_bytes);

/* Mathematically partition a slot into non-standard subframes from ToA & guard */
uint8_t dg_calc_subframes(uint32_t slot_us,
                          uint32_t guard_us,
                          uint32_t toa_us,
                          uint8_t queue_depth,
                          uint32_t *out_subframe_dur_us);

/* Initialize static lookahead action table */
void dg_horizon_init(dg_action_table_t *tbl, uint8_t self_node_id);

/* Build compact 10-byte piggyback metadata from node's own schedule */
void dg_horizon_pack_self_meta(const dg_schedule_out_t *sched,
                               uint8_t node_id,
                               uint32_t superframe_idx,
                               uint8_t queue_depth,
                               uint8_t event_flags,
                               float drift_ppm,
                               uint32_t bw_hz,
                               uint8_t payload_bytes,
                               dg_meta_t *out_meta);

/* Ingest piggybacked metadata from any node (self or neighbor) & project H SFs ahead */
void dg_horizon_ingest_meta(dg_action_table_t *tbl,
                            const dg_meta_t *meta,
                            uint32_t current_sf,
                            uint32_t now_ms,
                            uint32_t bw_hz,
                            uint32_t guard_us,
                            uint8_t payload_bytes);

/* Advance horizon table by 1 superframe (shifts lookahead window forward) */
void dg_horizon_advance(dg_action_table_t *tbl, uint32_t new_base_sf);

/* Check if self's planned action conflicts with ANY neighbor at horizon step h */
bool dg_horizon_check_conflict(const dg_action_table_t *tbl,
                               uint8_t h,
                               uint8_t self_id,
                               uint8_t ch,
                               uint8_t slot,
                               uint8_t subframe_mask,
                               uint8_t *out_conflict_node_id);

/* Pre-emptive resolve self's conflict BEFORE TX using deterministic hop rules */
bool dg_horizon_resolve_self(dg_action_table_t *tbl,
                             uint8_t h,
                             uint8_t self_id,
                             dg_schedule_out_t *io_sched,
                             uint8_t *io_subframe_mask,
                             uint8_t *out_event_flags);

/* --------------------------------------------------------------------------
 * Multi-Channel Spatial-TDMA Graph-Coloring Scheduler (v5+)
 *
 * Schedules multiple parallel directed links (TX -> RX) inside a SINGLE
 * time-slot using:
 *   1. Half-duplex constraint (node cannot TX+RX or be in 2 links in same slot)
 *   2. Spatial reuse via visibility/interference adjacency graph
 *      (u->v and x->y share (slot, ch) iff u does not hear y AND x does not hear v)
 *   3. Frequency reuse (interfering pairs move to another ch in SAME time-slot)
 *   4. Adjacent-channel desense guard for SX127x (RSSI > DG_ACR_DESENSE_DBM)
 * -------------------------------------------------------------------------- */
#define DG_INTERF_THRESHOLD_DBM (-108)
#define DG_ACR_DESENSE_DBM      (-45)

typedef struct {
    uint8_t  node_count;
    uint8_t  node_ids[DG_MAX_TRACKED_NODES];
    int8_t   rssi_dbm[DG_MAX_TRACKED_NODES][DG_MAX_TRACKED_NODES];
    uint16_t adj_mask[DG_MAX_TRACKED_NODES]; /* bit j = node j within interference range */
} dg_graph_t;

typedef struct {
    uint8_t tx_id;
    uint8_t rx_id;
    uint8_t priority;   /* higher scheduled first */
    uint8_t pref_ch;    /* preferred frequency channel (0..DG_MAX_CHANNELS-1) */
} dg_link_req_t;

typedef struct {
    uint8_t tx_id;
    uint8_t rx_id;
    uint8_t slot;
    uint8_t channel_idx;
} dg_link_assign_t;

void    dg_graph_init(dg_graph_t *g);
void    dg_graph_set_edge(dg_graph_t *g, uint8_t u_id, uint8_t v_id, int8_t rssi_dbm);
bool    dg_graph_can_reuse_freq(const dg_graph_t *g,
                                uint8_t tx_a, uint8_t rx_a, uint8_t ch_a,
                                uint8_t tx_b, uint8_t rx_b, uint8_t ch_b);

/* Returns number of time-slots used (0 on error). Fills out_assigns[0..num_reqs-1]. */
uint8_t dg_horizon_schedule_links(const dg_graph_t *g,
                                  const dg_link_req_t *reqs,
                                  uint8_t num_reqs,
                                  uint8_t max_slots,
                                  uint8_t num_channels,
                                  dg_link_assign_t *out_assigns);

#ifdef __cplusplus
}
#endif

#endif /* DG_HORIZON_H */
