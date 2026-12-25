/*
 * DinGrid — Deterministic Hash & Coordinator-Free Slot Scheduler
 */
#ifndef DG_SCHEDULER_H
#define DG_SCHEDULER_H

#include "dg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

uint32_t dg_hash_u32(uint32_t x);
uint8_t  dg_scheduler_pick_slot(uint16_t occupied_bm,
                                uint8_t preferred_slot,
                                uint8_t node_id,
                                uint32_t superframe_idx,
                                bool need_hop);

#ifdef __cplusplus
}
#endif

#endif /* DG_SCHEDULER_H */
