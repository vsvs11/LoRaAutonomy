/*
 * DinGrid — Top-Level Hardware-Agnostic C99 Facade API
 *
 * Zero malloc/free. Zero MCU/RTOS/driver dependencies.
 * Copyright 2026 vsvs11 — Apache License 2.0
 */
#ifndef DINGRID_H
#define DINGRID_H

#include "dg_types.h"
#include "dg_weights.h"
#include "dg_kalman.h"
#include "dg_channel.h"
#include "dg_policy.h"
#include "dg_scheduler.h"
#include "dg_log.h"
#include "dg_horizon.h"
#include "dg_tsch.h"
#include "dg_frame.h"
#include "dg_arq.h"

#ifdef __cplusplus
extern "C" {
#endif

void     dg_init(dg_ctx_t *ctx, uint8_t node_id);
void     dg_init_with_freqs(dg_ctx_t *ctx, uint8_t node_id, const uint32_t freqs_hz[DG_MAX_CHANNELS]);
void     dg_reset_to_base(dg_ctx_t *ctx);

void     dg_ingest_peer_timing(dg_ctx_t *ctx, uint8_t peer_id, float offset_meas_us, uint32_t now_ms);
void     dg_ingest_channel_sample(dg_ctx_t *ctx, uint8_t ch_idx, float rssi_or_noise_dbm, float snr_db, bool crc_ok);
void     dg_compute_schedule(dg_ctx_t *ctx, const dg_telemetry_in_t *in, dg_schedule_out_t *out);
void     dg_online_update(dg_ctx_t *ctx, float pdr, float norm_energy, float norm_collisions, float *out_reward);

uint16_t dg_export_logs(const dg_ctx_t *ctx, dg_bin_log_t *out, uint16_t max_items);
void     dg_get_stats(const dg_ctx_t *ctx, dg_stats_t *out);

#ifdef __cplusplus
}
#endif

#endif /* DINGRID_H */
