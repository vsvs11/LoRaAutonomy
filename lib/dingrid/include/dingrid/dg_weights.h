/*
 * DinGrid — Baseline weights exported by Pi 5 offline trainer.
 * Calibrated from 5 live RF pts: RSSI = 0.892 * P_tx + (-78.54) dBm
 * Validation: reward=+1.1810 (base +0.8644), PDR=95.9%, energy=0.209
 * Checksum (CRC32): 0x03468AC5
 */
#ifndef DG_WEIGHTS_H
#define DG_WEIGHTS_H

#include "dg_types.h"

#define DG_WEIGHTS_VERSION      3U
#define DG_WEIGHTS_CRC32        0x03468AC5UL

/* Default 2-state Kalman noise parameters (offset_us, drift_ppm) */
#define DG_KF_Q_OFFSET          (25.0f)
#define DG_KF_Q_DRIFT           (0.08f)
#define DG_KF_R_MEAS            (120.0f)

static const float DG_BASE_W[DG_NUM_OUTPUTS][DG_NUM_FEATURES] = {
    /* tx_pwr_norm */
    {  +0.1525f,  +0.0073f,  -2.6936f,  +0.7681f,  +0.2275f,  -0.6627f },
    /* sf_norm */
    {  +0.1657f,  +0.2257f,  -1.9326f,  -0.1719f,  +0.0997f,  +0.0940f },
    /* channel_switch_urgency */
    {  +0.4610f,  +2.3601f,  +2.3725f,  -0.8155f,  -0.8783f,  +2.5750f },
    /* guard_bias */
    {  +0.0277f,  +0.5137f,  -1.2473f,  +0.3369f,  +2.3543f,  -0.0661f }
};

static const float DG_BASE_B[DG_NUM_OUTPUTS] = {
     +1.2535f,  +1.3573f,  +2.0031f,  +0.9204f
};

#endif /* DG_WEIGHTS_H */
