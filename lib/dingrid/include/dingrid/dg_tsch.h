/*
 * DinGrid — IEEE 802.15.4e TSCH Slotframe & Adaptive Channel Hopping
 * Pure C99, zero heap allocation.
 */
#ifndef DG_TSCH_H
#define DG_TSCH_H

#include "dg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DG_TSCH_MAX_HOP_LEN     16U
#define DG_TSCH_CELL_MAX        16U

typedef enum {
    DG_CELL_IDLE   = 0,
    DG_CELL_BEACON = 1,
    DG_CELL_TX     = 2,
    DG_CELL_RX     = 3,
    DG_CELL_TXRX   = 4,
    DG_CELL_SHARED = 5
} dg_cell_type_t;

typedef struct {
    uint8_t        slot_offset;   /* 0..slotframe_len-1 */
    uint8_t        ch_offset;     /* TSCH channelOffset */
    uint8_t        peer_id;       /* 0 = broadcast/shared */
    dg_cell_type_t type;
    bool           active;
} dg_tsch_cell_t;

typedef struct {
    uint64_t       asn;                           /* Absolute Slot Number (monotonic) */
    uint8_t        slotframe_len;                 /* Slots per slotframe (default DG_MAX_SLOTS) */
    uint8_t        hop_len;                       /* Active hopping sequence length */
    uint8_t        hop_seq[DG_TSCH_MAX_HOP_LEN];  /* Channel indices (0..DG_MAX_CHANNELS-1) */
    uint32_t       blacklist_mask;                /* Bit c = channel c blacklisted (jammed) */
    dg_tsch_cell_t cells[DG_TSCH_CELL_MAX];
    uint8_t        cell_count;
} dg_tsch_t;

void    dg_tsch_init(dg_tsch_t *t, uint8_t slotframe_len);
void    dg_tsch_set_hop_seq(dg_tsch_t *t, const uint8_t *seq, uint8_t len);
void    dg_tsch_set_blacklist(dg_tsch_t *t, uint32_t blacklist_mask);

/* Advance ASN by delta slots and return active channel for given ch_offset.
 * Guarantees at least 1 usable channel even if caller attempts to blacklist all. */
uint8_t dg_tsch_advance(dg_tsch_t *t, uint32_t delta_slots);
uint8_t dg_tsch_pick_channel(const dg_tsch_t *t, uint64_t asn, uint8_t ch_offset);

bool    dg_tsch_add_cell(dg_tsch_t *t, uint8_t slot_offset, uint8_t ch_offset,
                         uint8_t peer_id, dg_cell_type_t type);
const dg_tsch_cell_t *dg_tsch_lookup_cell(const dg_tsch_t *t, uint8_t slot_offset);

#ifdef __cplusplus
}
#endif

#endif /* DG_TSCH_H */
