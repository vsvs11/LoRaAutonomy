/*
 * DinGrid — Deterministic Hash & Coordinator-Free Slot Scheduler
 * Pure C99, zero heap allocation.
 */
#include "dingrid/dg_scheduler.h"

uint32_t dg_hash_u32(uint32_t x) {
    x += 0x9E3779B9UL;
    x = (x ^ (x >> 16)) * 0x85EBCA6BUL;
    x = (x ^ (x >> 13)) * 0xC2B2AE35UL;
    return x ^ (x >> 16);
}

uint8_t dg_scheduler_pick_slot(uint16_t occupied_bm,
                               uint8_t preferred_slot,
                               uint8_t node_id,
                               uint32_t superframe_idx,
                               bool need_hop) {
    if (!need_hop && preferred_slot > 0U && preferred_slot < DG_MAX_SLOTS) {
        return preferred_slot;
    }

    uint8_t slave_slots = (uint8_t)(DG_MAX_SLOTS - 1U);
    uint32_t h = dg_hash_u32((uint32_t)node_id * 2654435761UL ^ (superframe_idx * 40503UL));
    uint8_t start = (uint8_t)(h % slave_slots);
    /* Any stride 1..slave_slots-1 is coprime when DG_MAX_SLOTS-1 is prime (11) */
    uint8_t step = (uint8_t)(1U + ((h >> 8) % (slave_slots - 1U)));

    for (uint8_t i = 0; i < slave_slots; i++) {
        uint8_t cand = (uint8_t)(1U + ((start + (uint32_t)i * step) % slave_slots));
        if ((occupied_bm & (uint16_t)(1U << cand)) == 0U) {
            return cand;
        }
    }
    return (uint8_t)(1U + (node_id % slave_slots));
}
