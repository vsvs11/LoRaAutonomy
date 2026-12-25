/*
 * DinGrid — Block 2: EWMA + 2-State Markov Channel Estimator
 */
#ifndef DG_CHANNEL_H
#define DG_CHANNEL_H

#include "dg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

void    dg_channel_init(dg_channel_est_t channels[DG_MAX_CHANNELS],
                        const uint32_t freqs_hz[DG_MAX_CHANNELS]);
void    dg_channel_update(dg_channel_est_t channels[DG_MAX_CHANNELS],
                          uint8_t ch_idx,
                          float rssi_or_noise_dbm,
                          float snr_db,
                          bool crc_ok);
uint8_t dg_channel_select(const dg_channel_est_t channels[DG_MAX_CHANNELS],
                          uint8_t current_ch,
                          float switch_urgency,
                          uint8_t node_id,
                          uint32_t superframe_idx,
                          bool *out_switched);

#ifdef __cplusplus
}
#endif

#endif /* DG_CHANNEL_H */
