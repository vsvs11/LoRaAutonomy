/*
 * DinGrid — Baseline weights exported by Multi-Core C99 CEM Trainer (v5).
 * Trained on Pi 5 (4 cores, 90.0 s, 862 gens, 4.45 M node-SF/s).
 * Calibrated on live 433 MHz sweep + Apollo-15 burst + 12-node hierarchy.
 * Holdout (16 seeds x 600 SF): fit=-0.9120 (v4 -2.2932), PDR=61.43%, E=6.20 mJ, Guard=9834 us, KF_RMSE=97.77 ppm
 * Checksum (CRC32): 0x75872F6A
 */
#ifndef DG_WEIGHTS_H
#define DG_WEIGHTS_H

#include "dg_types.h"

#define DG_WEIGHTS_VERSION      5U
#define DG_WEIGHTS_CRC32        0x75872F6AUL

/* Optimized 2-state Kalman noise parameters (offset_us, drift_ppm) */
#define DG_KF_Q_OFFSET          (24.7689f)
#define DG_KF_Q_DRIFT           (0.0896f)
#define DG_KF_R_MEAS            (119.6882f)

static const float DG_BASE_W[DG_NUM_OUTPUTS][DG_NUM_FEATURES] = {
    /* tx_pwr_norm */
    {  -0.2382f,  -0.5075f,  -2.7775f,  -0.2663f,  -1.0804f,  -1.0381f },
    /* sf_norm */
    {  +0.2435f,  -0.1696f,  -2.4398f,  +0.4096f,  +0.0248f,  -1.1149f },
    /* channel_switch_urgency */
    {  +2.0480f,  -0.9062f,  +2.6275f,  +0.5991f,  +1.8051f,  +1.1358f },
    /* guard_bias */
    {  -1.8859f,  +2.1762f,  -1.8996f,  +0.4862f,  +0.6181f,  -0.1885f }
};

static const float DG_BASE_B[DG_NUM_OUTPUTS] = {
      +0.4786f,  -2.2695f,  +0.7457f,  +2.8101f
};

#endif /* DG_WEIGHTS_H */
