/*
 * DinGrid — IEEE 802.15.4e TSCH Slotframe & Adaptive Channel Hopping
 * Pure C99, zero heap allocation.
 */
#include "dingrid/dg_tsch.h"
#include <string.h>

void dg_tsch_init(dg_tsch_t *t, uint8_t slotframe_len) {
    if (!t) return;
    memset(t, 0, sizeof(*t));
    t->slotframe_len = (slotframe_len >= 2U && slotframe_len <= DG_MAX_SLOTS)
                       ? slotframe_len : DG_MAX_SLOTS;
    /* Coprime-like spread across 4 channels (avoids staying on adjacent freqs) */
    static const uint8_t def_hop[8] = { 0, 2, 1, 3, 2, 0, 3, 1 };
    t->hop_len = 8U;
    memcpy(t->hop_seq, def_hop, sizeof(def_hop));
    t->blacklist_mask = 0U;
}

void dg_tsch_set_hop_seq(dg_tsch_t *t, const uint8_t *seq, uint8_t len) {
    if (!t || !seq || len == 0U) return;
    if (len > DG_TSCH_MAX_HOP_LEN) len = DG_TSCH_MAX_HOP_LEN;
    for (uint8_t i = 0; i < len; i++) {
        t->hop_seq[i] = (uint8_t)(seq[i] % DG_MAX_CHANNELS);
    }
    t->hop_len = len;
}

void dg_tsch_set_blacklist(dg_tsch_t *t, uint32_t blacklist_mask) {
    if (!t) return;
    /* Ensure at least one channel in 0..DG_MAX_CHANNELS-1 remains usable */
    uint32_t full_mask = (1UL << DG_MAX_CHANNELS) - 1UL;
    if ((blacklist_mask & full_mask) == full_mask) {
        blacklist_mask = 0U;
    }
    t->blacklist_mask = blacklist_mask & full_mask;
}

uint8_t dg_tsch_pick_channel(const dg_tsch_t *t, uint64_t asn, uint8_t ch_offset) {
    if (!t || t->hop_len == 0U) return 0U;
    uint32_t base = (uint32_t)((asn + (uint64_t)ch_offset) % (uint64_t)t->hop_len);
    for (uint32_t k = 0; k < (uint32_t)t->hop_len; k++) {
        uint8_t ch = t->hop_seq[(base + k) % t->hop_len];
        if ((t->blacklist_mask & (1UL << ch)) == 0U) {
            return ch;
        }
    }
    return t->hop_seq[base];
}

uint8_t dg_tsch_advance(dg_tsch_t *t, uint32_t delta_slots) {
    if (!t) return 0U;
    t->asn += (uint64_t)delta_slots;
    return dg_tsch_pick_channel(t, t->asn, 0U);
}

bool dg_tsch_add_cell(dg_tsch_t *t, uint8_t slot_offset, uint8_t ch_offset,
                      uint8_t peer_id, dg_cell_type_t type) {
    if (!t || slot_offset >= t->slotframe_len) return false;
    for (uint8_t i = 0; i < t->cell_count; i++) {
        if (t->cells[i].active && t->cells[i].slot_offset == slot_offset) {
            t->cells[i].ch_offset = ch_offset;
            t->cells[i].peer_id   = peer_id;
            t->cells[i].type      = type;
            return true;
        }
    }
    if (t->cell_count >= DG_TSCH_CELL_MAX) return false;
    dg_tsch_cell_t *c = &t->cells[t->cell_count++];
    c->slot_offset = slot_offset;
    c->ch_offset   = ch_offset;
    c->peer_id     = peer_id;
    c->type        = type;
    c->active      = true;
    return true;
}

const dg_tsch_cell_t *dg_tsch_lookup_cell(const dg_tsch_t *t, uint8_t slot_offset) {
    if (!t) return NULL;
    for (uint8_t i = 0; i < t->cell_count; i++) {
        if (t->cells[i].active && t->cells[i].slot_offset == slot_offset) {
            return &t->cells[i];
        }
    }
    return NULL;
}
