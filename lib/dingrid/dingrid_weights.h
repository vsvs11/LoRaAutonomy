/*
 * DinGrid — Baseline weights exported by Pi 5 offline trainer.
 * Calibrated from 5 live RF pts: RSSI = 0.892 * P_tx + (-78.54) dBm
 * Eval: reward=+1.2404 (base +0.9676), PDR=98.3%, energy=0.158
 * Checksum (CRC32): 0x16A93EB9
 *
 * Pure C99, zero dynamic memory. Regenerate via tools/dingrid/train_dingrid.py.
 */
#ifndef DINGRID_WEIGHTS_H
#define DINGRID_WEIGHTS_H

#include <stdint.h>

#define DG_WEIGHTS_VERSION      2U
#define DG_WEIGHTS_CRC32        0x16A93EB9UL
#define DG_NUM_FEATURES         6U
#define DG_NUM_OUTPUTS          4U   /* [0]=tx_pwr_norm, [1]=sf_norm, [2]=channel_bias, [3]=guard_bias */

/* Weight & learning-rate safety clamps */
#define DG_W_MIN                (-3.0f)
#define DG_W_MAX                ( 3.0f)
#define DG_ONLINE_LR            (0.008f)
#define DG_ROLLBACK_STREAK      5U
#define DG_ROLLBACK_REWARD_THR  (-0.35f)

/* Default 2-state Kalman noise parameters (offset_us, drift_ppm) */
#define DG_KF_Q_OFFSET          (25.0f)
#define DG_KF_Q_DRIFT           (0.08f)
#define DG_KF_R_MEAS            (120.0f)

/* Baseline perceptron weight matrix [output][feature] + bias [output] */
static const float DG_BASE_W[DG_NUM_OUTPUTS][DG_NUM_FEATURES] = {
    /* tx_pwr_norm */
    {  -0.1229f,  +0.1349f,  -1.9570f,  +0.5743f,  -0.2983f,  -0.5819f },
    /* sf_norm */
    {  +0.1815f,  +0.0922f,  -1.9117f,  +0.1378f,  +0.4537f,  -0.0575f },
    /* channel_switch_urgency */
    {  +0.8733f,  +1.2329f,  -0.6205f,  +0.9950f,  +1.5920f,  +2.7178f },
    /* guard_bias */
    {  -0.4453f,  -0.2720f,  -0.1072f,  +1.0607f,  -0.4094f,  +2.4543f }
};

static const float DG_BASE_B[DG_NUM_OUTPUTS] = {
     +1.2865f,  +0.9646f,  +1.5504f,  +1.4965f
};

#endif /* DINGRID_WEIGHTS_H */
