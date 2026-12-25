/*
 * DinGrid — Block 1: 2-state Kalman Filter [offset_us, drift_ppm]
 */
#ifndef DG_KALMAN_H
#define DG_KALMAN_H

#include "dg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

void  dg_kalman_init(dg_kalman_peer_t peers[DG_MAX_PEERS]);
void  dg_kalman_update(dg_kalman_peer_t peers[DG_MAX_PEERS],
                       uint8_t self_id,
                       uint8_t peer_id,
                       float offset_meas_us,
                       uint32_t now_ms);
void  dg_kalman_worst_case(const dg_kalman_peer_t peers[DG_MAX_PEERS],
                           float *out_max_abs_drift_ppm,
                           float *out_max_offset_sigma_us);
uint32_t dg_kalman_guard_time_us(const dg_kalman_peer_t peers[DG_MAX_PEERS],
                                 float superframe_sec,
                                 float bias_us);

#ifdef __cplusplus
}
#endif

#endif /* DG_KALMAN_H */
