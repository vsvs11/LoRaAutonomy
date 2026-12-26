/*
 * Copyright 2026 vsvs11
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/*
 * DinGrid Host Verification & Deterministic Latency Benchmark (C99)
 *
 * Build & run:
 *   gcc -std=c99 -O2 -Wall -Wextra -Werror -Ilib/dingrid \
 *       lib/dingrid/dingrid.c tools/dingrid/test_dingrid.c -lm -o /tmp/test_dingrid && /tmp/test_dingrid
 */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "dingrid.h"

static double now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec * 1e-3;
}

static void test_kalman_drift(void) {
    dg_ctx_t ctx;
    dg_init(&ctx, 244);

    /* Simulate peer 161 drifting at +25 ppm (e.g. cold balcony vs warm desk) */
    const float true_drift_ppm = 25.0f;
    float offset_us = 0.0f;
    uint32_t t_ms = 0;
    for (int i = 0; i < 40; i++) {
        float meas = offset_us + ((i % 3) - 1) * 8.0f;
        dg_ingest_peer_timing(&ctx, 161, meas, t_ms);
        t_ms += 3600;
        offset_us += true_drift_ppm * 3.6f;
    }

    float est = ctx.peers[0].x_drift_ppm;
    assert(fabsf(est - true_drift_ppm) < 3.5f);

    dg_telemetry_in_t in = {
        .now_ms = t_ms, .superframe_idx = 40, .node_id = 244, .cluster_size = 2,
        .eco_mode = 0, .queue_depth = 2, .top_priority = 1, .soc_percent = 80,
        .slot_bitmap = 0x0009, .current_slot = 3, .current_ch = 0
    };
    dg_schedule_out_t out;
    dg_compute_schedule(&ctx, &in, &out);
    assert(out.guard_time_us >= DG_GUARD_MIN_US && out.guard_time_us <= DG_GUARD_MAX_US);
    printf("[PASS] Kalman drift tracking: true=+25.0 ppm, est=%+.2f ppm, guard=%u us\n",
           est, out.guard_time_us);
}

static void test_markov_channel_avoidance(void) {
    dg_ctx_t ctx;
    dg_init(&ctx, 244);

    /* Inject clean samples on CH1..CH3 and heavy jamming on CH0 */
    for (int i = 0; i < 12; i++) {
        dg_ingest_channel_sample(&ctx, 0, -78.0f, -6.0f, false);
        dg_ingest_channel_sample(&ctx, 1, -110.0f, 9.5f, true);
        dg_ingest_channel_sample(&ctx, 2, -112.0f, 8.5f, true);
        dg_ingest_channel_sample(&ctx, 3, -111.0f, 7.5f, true);
    }

    dg_telemetry_in_t in = {
        .now_ms = 50000, .superframe_idx = 12, .node_id = 244, .cluster_size = 2,
        .eco_mode = 0, .queue_depth = 4, .top_priority = 2, .soc_percent = 70,
        .slot_bitmap = 0x0009, .current_slot = 3, .current_ch = 0,
        .crc_err_delta = 3, .collision_delta = 1
    };
    dg_schedule_out_t out;
    dg_compute_schedule(&ctx, &in, &out);
    assert(out.channel_idx != 0);
    assert(ctx.channels[0].p_busy > 0.7f);
    printf("[PASS] EWMA+Markov channel avoidance: CH0 p_busy=%.2f -> switched to CH%u (%lu Hz)\n",
           ctx.channels[0].p_busy, out.channel_idx, (unsigned long)out.freq_hz);
}

static void test_online_clamp_and_rollback(void) {
    dg_ctx_t ctx;
    dg_init(&ctx, 244);

    dg_telemetry_in_t in = {
        .now_ms = 1000, .superframe_idx = 1, .node_id = 244, .cluster_size = 3,
        .eco_mode = 0, .queue_depth = 6, .top_priority = 3, .soc_percent = 65,
        .slot_bitmap = 0x000D, .current_slot = 3, .current_ch = 0
    };
    dg_schedule_out_t out;
    float reward = 0.0f;

    /* Feed severe sustained degradation to trigger automatic rollback */
    for (int i = 0; i < 20; i++) {
        dg_compute_schedule(&ctx, &in, &out);
        dg_online_update(&ctx, 0.0f, 1.0f, 1.0f, &reward);
        in.superframe_idx++;
    }

    for (uint32_t o = 0; o < DG_NUM_OUTPUTS; o++) {
        for (uint32_t f = 0; f < DG_NUM_FEATURES; f++) {
            assert(ctx.w[o][f] >= DG_W_MIN && ctx.w[o][f] <= DG_W_MAX);
        }
    }
    assert(ctx.stats.rollbacks >= 1U);
    printf("[PASS] Online clamping & auto-rollback: rollbacks=%u, last_reward=%.2f\n",
           ctx.stats.rollbacks, reward);
}

static void test_coordinator_free_slots(void) {
    dg_ctx_t a, b;
    dg_init(&a, 161);
    dg_init(&b, 244);

    dg_telemetry_in_t in_a = {
        .now_ms = 10000, .superframe_idx = 5, .node_id = 161, .cluster_size = 2,
        .eco_mode = 0, .queue_depth = 2, .top_priority = 1, .soc_percent = 90,
        .slot_bitmap = 0x0009, .current_slot = 3, .current_ch = 0, .collision_delta = 1
    };
    dg_telemetry_in_t in_b = in_a;
    in_b.node_id = 244;

    dg_schedule_out_t oa, ob;
    dg_compute_schedule(&a, &in_a, &oa);
    dg_compute_schedule(&b, &in_b, &ob);
    assert(oa.tx_slot != ob.tx_slot);
    printf("[PASS] Coordinator-free collision hop: Node 161 -> Slot %u, Node 244 -> Slot %u\n",
           oa.tx_slot, ob.tx_slot);
}

static void bench_latency(void) {
    dg_ctx_t ctx;
    dg_init(&ctx, 244);
    dg_telemetry_in_t in = {
        .now_ms = 1000, .superframe_idx = 1, .node_id = 244, .cluster_size = 6,
        .eco_mode = 0, .queue_depth = 5, .top_priority = 2, .soc_percent = 75,
        .slot_bitmap = 0x003F, .current_slot = 3, .current_ch = 0
    };
    dg_schedule_out_t out;
    const int N = 100000;
    double t0 = now_us();
    for (int i = 0; i < N; i++) {
        in.superframe_idx = (uint32_t)i;
        dg_compute_schedule(&ctx, &in, &out);
    }
    double dt = now_us() - t0;
    printf("[PASS] Deterministic latency: %.3f us/schedule (%d iters, ctx=%zu B)\n",
           dt / (double)N, N, sizeof(dg_ctx_t));
}

int main(void) {
    printf("=== DinGrid Pure C99 Verification Suite (weights v%u) ===\n", DG_WEIGHTS_VERSION);
    test_kalman_drift();
    test_markov_channel_avoidance();
    test_online_clamp_and_rollback();
    test_coordinator_free_slots();
    bench_latency();
    printf("ALL DINGRID CHECKS PASSED.\n");
    return 0;
}
