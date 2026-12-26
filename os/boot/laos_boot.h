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

#ifndef LAOS_BOOT_H
#define LAOS_BOOT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LAOS_BOOT_MAGIC   0x534F414CUL /* "LAOS" LE */
#define LAOS_SLOT_COUNT   2U

typedef enum {
    LAOS_SLOT_EMPTY   = 0,
    LAOS_SLOT_PENDING = 1,
    LAOS_SLOT_VALID   = 2,
    LAOS_SLOT_BAD     = 3,
} laos_slot_state_t;

typedef struct {
    uint32_t magic;
    uint32_t version;       /* Monotonic anti-rollback counter */
    uint32_t payload_len;
    uint32_t payload_crc32;
    uint8_t  mac[8];        /* SipHash-2-4 auth tag */
} laos_img_hdr_t;

typedef struct {
    uint8_t           state;
    uint32_t          version;
    uint32_t          crc32;
    uint32_t          size;
    uint32_t          boot_attempts;
} laos_slot_info_t;

typedef struct {
    laos_slot_info_t slots[LAOS_SLOT_COUNT];
    uint8_t          active_slot;
    uint32_t         min_allowed_version;
} laos_boot_ctrl_t;

uint32_t laos_crc32(const uint8_t *data, size_t len);
void     laos_boot_init(laos_boot_ctrl_t *bc, uint32_t initial_version);
int      laos_boot_verify_image(const laos_boot_ctrl_t *bc,
                                const uint8_t auth_key[16],
                                const uint8_t *img,
                                size_t img_len);
int      laos_boot_stage_ota(laos_boot_ctrl_t *bc,
                             const uint8_t auth_key[16],
                             const uint8_t *img,
                             size_t img_len);
uint8_t  laos_boot_select_slot(laos_boot_ctrl_t *bc);
void     laos_boot_confirm(laos_boot_ctrl_t *bc);

#ifdef __cplusplus
}
#endif

#endif /* LAOS_BOOT_H */
