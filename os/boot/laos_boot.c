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

#include "laos_boot.h"
#include "dingrid/dg_crypto.h"
#include <string.h>

uint32_t laos_crc32(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFUL;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1U) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
        }
    }
    return ~crc;
}

void laos_boot_init(laos_boot_ctrl_t *bc, uint32_t initial_version) {
    memset(bc, 0, sizeof(*bc));
    bc->active_slot = 0;
    bc->min_allowed_version = initial_version;
    bc->slots[0].state = LAOS_SLOT_VALID;
    bc->slots[0].version = initial_version;
}

int laos_boot_verify_image(const laos_boot_ctrl_t *bc,
                           const uint8_t auth_key[16],
                           const uint8_t *img,
                           size_t img_len) {
    if (!bc || !auth_key || !img || img_len < sizeof(laos_img_hdr_t)) return -1;
    laos_img_hdr_t hdr;
    memcpy(&hdr, img, sizeof(hdr));
    if (hdr.magic != LAOS_BOOT_MAGIC) return -2;            /* bad magic */
    if (hdr.version < bc->min_allowed_version) return -3;   /* rollback attack */
    if (sizeof(hdr) + hdr.payload_len != img_len) return -4;/* truncated */
    const uint8_t *pay = img + sizeof(hdr);
    if (laos_crc32(pay, hdr.payload_len) != hdr.payload_crc32) return -5; /* crc */
    uint64_t tag = dg_siphash24(auth_key, pay, hdr.payload_len) ^ hdr.version;
    uint8_t exp[8];
    for (int i = 0; i < 8; i++) exp[i] = (uint8_t)((tag >> (i * 8)) & 0xFFU);
    if (dg_ct_memcmp(exp, hdr.mac, 8) != 0) return -6;      /* bad signature */
    return 0;
}

int laos_boot_stage_ota(laos_boot_ctrl_t *bc,
                        const uint8_t auth_key[16],
                        const uint8_t *img,
                        size_t img_len) {
    int rc = laos_boot_verify_image(bc, auth_key, img, img_len);
    if (rc != 0) return rc;
    laos_img_hdr_t hdr;
    memcpy(&hdr, img, sizeof(hdr));
    uint8_t next = (uint8_t)((bc->active_slot + 1U) % LAOS_SLOT_COUNT);
    bc->slots[next].state = LAOS_SLOT_PENDING;
    bc->slots[next].version = hdr.version;
    bc->slots[next].crc32 = hdr.payload_crc32;
    bc->slots[next].size = hdr.payload_len;
    bc->slots[next].boot_attempts = 0;
    bc->active_slot = next;
    return (int)next;
}

uint8_t laos_boot_select_slot(laos_boot_ctrl_t *bc) {
    laos_slot_info_t *cur = &bc->slots[bc->active_slot];
    if (cur->state == LAOS_SLOT_PENDING) {
        if (cur->boot_attempts >= 3U) {
            /* Auto-rollback to other valid slot */
            cur->state = LAOS_SLOT_BAD;
            uint8_t fb = (uint8_t)((bc->active_slot + 1U) % LAOS_SLOT_COUNT);
            if (bc->slots[fb].state == LAOS_SLOT_VALID) {
                bc->active_slot = fb;
            }
        } else {
            cur->boot_attempts++;
        }
    }
    return bc->active_slot;
}

void laos_boot_confirm(laos_boot_ctrl_t *bc) {
    laos_slot_info_t *cur = &bc->slots[bc->active_slot];
    if (cur->state == LAOS_SLOT_PENDING || cur->state == LAOS_SLOT_VALID) {
        cur->state = LAOS_SLOT_VALID;
        cur->boot_attempts = 0;
        if (cur->version > bc->min_allowed_version) {
            bc->min_allowed_version = cur->version;
        }
    }
}
