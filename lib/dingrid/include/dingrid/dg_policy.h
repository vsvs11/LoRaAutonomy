/*
 * DinGrid — Block 3: Compact Clamped Perceptron & Safe Online Adaptation
 */
#ifndef DG_POLICY_H
#define DG_POLICY_H

#include "dg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

void  dg_policy_reset_to_base(dg_policy_t *pol);
void  dg_policy_infer(dg_policy_t *pol,
                      const float features[DG_NUM_FEATURES],
                      float out[DG_NUM_OUTPUTS]);
float dg_policy_online_update(dg_policy_t *pol,
                              float pdr,
                              float norm_energy,
                              float norm_collisions);

#ifdef __cplusplus
}
#endif

#endif /* DG_POLICY_H */
