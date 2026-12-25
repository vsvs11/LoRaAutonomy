#!/usr/bin/env python3
"""
DinGrid Offline Trainer (Pi 5 / Linux)

Loads real hardware RF measurements from stress_dataset.csv (if present),
fits a simple linear RSSI(tx_power) model, simulates heterogeneous LoRa
link scenarios (clean, distant, jammed, low battery, heavy load),
optimizes the 4x6 perceptron weights + biases, and exports C99 header:
    lib/dingrid/dingrid_weights.h

Copyright 2026 vsvs11 — Apache License 2.0
"""
import csv
import math
import os
import random
import zlib

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT_HEADER = os.path.join(REPO_ROOT, "lib", "dingrid", "dingrid_weights.h")
REAL_CSV = "/home/vladislav/.gemini/antigravity/scratch/dingrid_bench/stress_dataset.csv"

NUM_F = 6
NUM_O = 4
W_MIN, W_MAX = -3.0, 3.0


def load_real_rf_slope():
    """Fit RSSI = slope * tx_power + intercept from live Pi 5 <-> pizero sweep."""
    pts = []
    if os.path.exists(REAL_CSV):
        with open(REAL_CSV, newline="") as f:
            for row in csv.DictReader(f):
                try:
                    p = float(row["tx_power_dbm"])
                    r = float(row["rssi_244"])
                    pts.append((p, r))
                except (KeyError, ValueError):
                    pass
    if len(pts) >= 2:
        mx = sum(x for x, _ in pts) / len(pts)
        my = sum(y for _, y in pts) / len(pts)
        den = sum((x - mx) ** 2 for x, _ in pts)
        slope = sum((x - mx) * (y - my) for x, y in pts) / den if den > 1e-6 else 0.9
        intercept = my - slope * mx
        return slope, intercept, len(pts)
    return 0.9, -78.5, 0


def clamp(v, lo, hi):
    return lo if v < lo else (hi if v > hi else v)


def build_scenarios(rng, n=180):
    """Generate diverse D-FTDMA environments anchored to the real 433 MHz link."""
    scenarios = []
    for _ in range(n):
        q_depth = rng.randint(0, 12)
        prio = rng.randint(0, 3)
        # Path loss delta relative to our real indoor baseline (0 = home 2-wall, +35 = far field)
        extra_loss_db = rng.uniform(0.0, 38.0)
        noise_dbm = rng.uniform(-118.0, -90.0)
        soc = rng.randint(8, 100)
        cluster = rng.randint(1, 12)
        coll_crc = rng.randint(0, 4)
        scenarios.append((q_depth, prio, extra_loss_db, noise_dbm, soc, cluster, coll_crc))
    return scenarios


def eval_policy(W, B, scenarios, rf_slope, rf_intercept):
    total_r = 0.0
    total_pdr = 0.0
    total_e = 0.0
    for q_depth, prio, extra_loss_db, noise_dbm, soc, cluster, coll_crc in scenarios:
        # Estimated SNR at nominal 10 dBm before adaptation
        nom_rssi = rf_slope * 10.0 + rf_intercept - extra_loss_db
        est_snr = clamp(nom_rssi - noise_dbm, -20.0, 12.0)

        feat = [
            clamp(q_depth / 12.0, 0.0, 1.0),
            clamp(prio / 3.0, 0.0, 1.0),
            clamp((est_snr + 12.0) / 22.0, 0.0, 1.0),
            clamp(soc / 100.0, 0.0, 1.0),
            clamp(cluster / 12.0, 0.0, 1.0),
            clamp(coll_crc / 4.0, 0.0, 1.0),
        ]

        out = []
        for o in range(NUM_O):
            acc = B[o] + sum(W[o][f] * feat[f] for f in range(NUM_F))
            out.append(math.tanh(clamp(acc, -6.0, 6.0)))

        tx_pwr = 2.0 + 0.5 * (out[0] + 1.0) * 15.0  # 2..17 dBm
        sf = 7.0 + 0.5 * (out[1] + 1.0) * 5.0       # 7..12
        ch_sw = 0.5 * (out[2] + 1.0)                # 0..1

        # Resulting link SNR after policy choice
        rssi = rf_slope * tx_pwr + rf_intercept - extra_loss_db
        snr_margin = (rssi - noise_dbm) + (sf - 7.0) * 2.5 + ch_sw * (3.5 if coll_crc > 1 else 0.0)
        # Smooth logistic PDR model centered around SF7 decode threshold
        pdr = 1.0 / (1.0 + math.exp(-(snr_margin - 4.0) * 0.7))

        # Relative energy cost (TX power * Time-on-Air scaling ~ 2^(SF-7))
        pwr_lin = (10.0 ** (tx_pwr / 10.0)) / (10.0 ** (17.0 / 10.0))
        toa_norm = (2.0 ** (sf - 7.0)) / 32.0
        norm_energy = clamp(0.65 * pwr_lin + 0.35 * toa_norm, 0.0, 1.0)
        # Extra battery conservation value when SoC < 30%
        bat_factor = 1.8 if soc < 30 else 1.0

        # Residual collision rate drops when switching away from dirty channels
        norm_coll = clamp((coll_crc / 4.0) * (1.0 - 0.55 * ch_sw), 0.0, 1.0)

        # High priority packets weigh PDR heavier
        prio_w = 1.0 + 0.25 * prio
        reward = prio_w * 1.25 * pdr - bat_factor * 0.42 * norm_energy - 0.65 * norm_coll - 0.25
        total_r += reward
        total_pdr += pdr
        total_e += norm_energy

    n = len(scenarios)
    return total_r / n, total_pdr / n, total_e / n


def main():
    rng = random.Random(20261225)
    rf_slope, rf_intercept, n_real = load_real_rf_slope()
    print(f"Real RF calibration ({n_real} pts): RSSI = {rf_slope:.3f} * P_tx + ({rf_intercept:.2f}) dBm")

    scenarios = build_scenarios(rng, n=220)

    # Seed from initial structured weights
    W = [
        [ 0.20,  0.45, -0.85,  0.40,  0.10,  0.35],
        [ 0.05,  0.20, -0.95, -0.25,  0.15,  0.40],
        [ 0.10,  0.30, -0.60,  0.00,  0.25,  0.90],
        [ 0.05,  0.10, -0.35, -0.10,  0.35,  0.55],
    ]
    B = [0.15, -0.65, -0.10, 0.05]

    base_r, base_pdr, base_e = eval_policy(W, B, scenarios, rf_slope, rf_intercept)
    print(f"Baseline : reward={base_r:+.4f} | PDR={base_pdr*100:.1f}% | energy={base_e:.3f}")

    best_W = [row[:] for row in W]
    best_B = B[:]
    best_r, best_pdr, best_e = base_r, base_pdr, base_e

    # Evolutionary hill-climbing with decaying mutation sigma
    for step in range(400):
        sigma = 0.25 * (1.0 - step / 420.0) + 0.02
        cand_W = [[clamp(best_W[o][f] + rng.gauss(0.0, sigma), W_MIN, W_MAX) for f in range(NUM_F)] for o in range(NUM_O)]
        cand_B = [clamp(best_B[o] + rng.gauss(0.0, sigma), W_MIN, W_MAX) for o in range(NUM_O)]
        r, pdr, e = eval_policy(cand_W, cand_B, scenarios, rf_slope, rf_intercept)
        if r > best_r:
            best_W, best_B = cand_W, cand_B
            best_r, best_pdr, best_e = r, pdr, e

    print(f"Trained  : reward={best_r:+.4f} | PDR={best_pdr*100:.1f}% | energy={best_e:.3f}")

    # Deterministic CRC32 of exported weight array
    payload = ",".join(f"{v:.5f}" for row in best_W for v in row) + "|" + ",".join(f"{v:.5f}" for v in best_B)
    ck = zlib.crc32(payload.encode()) & 0xFFFFFFFF

    w_lines = []
    comments = [
        "tx_pwr_norm",
        "sf_norm",
        "channel_switch_urgency",
        "guard_bias",
    ]
    for o in range(NUM_O):
        vals = ", ".join(f"{best_W[o][f]:+8.4f}f" for f in range(NUM_F))
        w_lines.append(f"    /* {comments[o]} */\n    {{ {vals} }}")
    w_block = ",\n".join(w_lines)
    b_block = ", ".join(f"{best_B[o]:+8.4f}f" for o in range(NUM_O))

    header = f"""/*
 * DinGrid — Baseline weights exported by Pi 5 offline trainer.
 * Calibrated from {n_real} live RF pts: RSSI = {rf_slope:.3f} * P_tx + ({rf_intercept:.2f}) dBm
 * Eval: reward={best_r:+.4f} (base {base_r:+.4f}), PDR={best_pdr*100:.1f}%, energy={best_e:.3f}
 * Checksum (CRC32): 0x{ck:08X}
 *
 * Pure C99, zero dynamic memory. Regenerate via tools/dingrid/train_dingrid.py.
 */
#ifndef DINGRID_WEIGHTS_H
#define DINGRID_WEIGHTS_H

#include <stdint.h>

#define DG_WEIGHTS_VERSION      2U
#define DG_WEIGHTS_CRC32        0x{ck:08X}UL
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
static const float DG_BASE_W[DG_NUM_OUTPUTS][DG_NUM_FEATURES] = {{
{w_block}
}};

static const float DG_BASE_B[DG_NUM_OUTPUTS] = {{
    {b_block}
}};

#endif /* DINGRID_WEIGHTS_H */
"""
    with open(OUT_HEADER, "w") as f:
        f.write(header)
    print(f"Exported -> {OUT_HEADER} (CRC32=0x{ck:08X})")


if __name__ == "__main__":
    main()
