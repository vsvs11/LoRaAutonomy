/*
 * DinGrid — Block 3: Compact Clamped Perceptron & Safe Online Adaptation
 * Pure C99, zero heap allocation.
 */
#include "dingrid/dg_policy.h"
#include "dingrid/dg_weights.h"
#include <math.h>
#include <string.h>

static float pol_clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

void dg_policy_reset_to_base(dg_policy_t *pol) {
    if (pol == NULL) return;
    for (uint32_t o = 0; o < DG_NUM_OUTPUTS; o++) {
        for (uint32_t f = 0; f < DG_NUM_FEATURES; f++) {
            pol->w[o][f] = pol_clampf(DG_BASE_W[o][f], DG_W_MIN, DG_W_MAX);
        }
        pol->b[o] = pol_clampf(DG_BASE_B[o], DG_W_MIN, DG_W_MAX);
    }
    pol->ema_reward  = 0.0f;
    pol->bad_streak  = 0;
    pol->rolled_back = false;
}

void dg_policy_infer(dg_policy_t *pol,
                     const float features[DG_NUM_FEATURES],
                     float out[DG_NUM_OUTPUTS]) {
    if (pol == NULL || features == NULL || out == NULL) return;

    for (uint32_t o = 0; o < DG_NUM_OUTPUTS; o++) {
        float acc = pol->b[o];
        for (uint32_t f = 0; f < DG_NUM_FEATURES; f++) {
            acc += pol->w[o][f] * features[f];
        }
        out[o] = tanhf(pol_clampf(acc, -6.0f, 6.0f));
        pol->last_outputs[o] = out[o];
    }
    memcpy(pol->last_features, features, sizeof(float) * DG_NUM_FEATURES);
}

float dg_policy_online_update(dg_policy_t *pol,
                              float pdr,
                              float norm_energy,
                              float norm_collisions) {
    if (pol == NULL) return 0.0f;

    pdr             = pol_clampf(pdr, 0.0f, 1.0f);
    norm_energy     = pol_clampf(norm_energy, 0.0f, 1.0f);
    norm_collisions = pol_clampf(norm_collisions, 0.0f, 1.0f);

    float reward = pol_clampf(1.25f * pdr - 0.35f * norm_energy - 0.70f * norm_collisions - 0.25f,
                              -1.0f, 1.0f);
    pol->ema_reward = 0.85f * pol->ema_reward + 0.15f * reward;
    float advantage = reward - pol->ema_reward;

    if (pol->ema_reward < DG_ROLLBACK_REWARD_THR) {
        pol->bad_streak++;
        if (pol->bad_streak >= DG_ROLLBACK_STREAK) {
            dg_policy_reset_to_base(pol);
            pol->rolled_back = true;
            pol->rollbacks++;
            return reward;
        }
    } else {
        pol->bad_streak  = 0;
        pol->rolled_back = false;
    }

    for (uint32_t o = 0; o < DG_NUM_OUTPUTS; o++) {
        float y = pol->last_outputs[o];
        float grad = (1.0f - y * y) * advantage * DG_ONLINE_LR;
        for (uint32_t f = 0; f < DG_NUM_FEATURES; f++) {
            pol->w[o][f] = pol_clampf(pol->w[o][f] + grad * pol->last_features[f], DG_W_MIN, DG_W_MAX);
        }
        pol->b[o] = pol_clampf(pol->b[o] + grad, DG_W_MIN, DG_W_MAX);
    }

    pol->online_updates++;
    return reward;
}
