/*
 * DinGrid — Baseline weights exported by Pi 5 offline trainer (v4, real ToA energy).
 * Calibrated from 5 live RF pts: RSSI = 0.892 * P_tx + (-78.54) dBm
 * Validation: reward=+1.9183 (base +1.7408), PDR=96.54%, avgE=11.36 mJ, avgSF=7.00
 * Checksum (CRC32): 0x652370EE
 */
#ifndef DG_WEIGHTS_H
#define DG_WEIGHTS_H

#include "dg_types.h"

#define DG_WEIGHTS_VERSION      4U
#define DG_WEIGHTS_CRC32        0x652370EEUL

/* Default 2-state Kalman noise parameters (offset_us, drift_ppm) */
#define DG_KF_Q_OFFSET          (25.0f)
#define DG_KF_Q_DRIFT           (0.08f)
#define DG_KF_R_MEAS            (120.0f)

static const float DG_BASE_W[DG_NUM_OUTPUTS][DG_NUM_FEATURES] = {
    /* tx_pwr_norm */
    {  +0.0196f,  +0.1379f,  -3.0000f,  +0.1574f,  -0.0263f,  -0.4138f },
    /* sf_norm */
    {  +0.4182f,  -0.1778f,  -2.0490f,  -0.1883f,  +0.1112f,  -0.9801f },
    /* channel_switch_urgency */
    {  +2.0777f,  -0.4665f,  +2.8245f,  +0.4454f,  +1.8181f,  +1.0198f },
    /* guard_bias */
    {  -1.8732f,  +1.3376f,  -2.9952f,  -0.7183f,  -0.4814f,  -0.3766f }
};

static const float DG_BASE_B[DG_NUM_OUTPUTS] = {
     +1.1918f,  -2.4536f,  +0.5994f,  +2.3650f
};

#endif /* DG_WEIGHTS_H */
