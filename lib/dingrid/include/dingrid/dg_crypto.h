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

#ifndef DINGRID_CRYPTO_H
#define DINGRID_CRYPTO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DG_CRYPTO_KEY_LEN    32U
#define DG_CRYPTO_NONCE_LEN  12U
#define DG_CRYPTO_TAG_LEN     8U

/* 64-packet sliding anti-replay window state (zero heap). */
typedef struct {
    uint64_t highest_seq;
    uint64_t bitmap;
    int      initialized;
} dg_replay_window_t;

typedef struct {
    uint8_t key[DG_CRYPTO_KEY_LEN];
    uint8_t auth_key[16];
} dg_crypto_ctx_t;

/** Initialize cipher + SipHash-2-4 auth context from a 256-bit master key. */
void dg_crypto_init(dg_crypto_ctx_t *ctx, const uint8_t key[DG_CRYPTO_KEY_LEN]);

/** RFC 8439 ChaCha20 XOR stream cipher (in-place or out-of-place). */
void dg_chacha20_xor(const uint8_t key[DG_CRYPTO_KEY_LEN],
                     const uint8_t nonce[DG_CRYPTO_NONCE_LEN],
                     uint32_t counter,
                     const uint8_t *in,
                     uint8_t *out,
                     size_t len);

/** SipHash-2-4 64-bit keyed MAC (fast, constant-time, zero heap). */
uint64_t dg_siphash24(const uint8_t key[16], const uint8_t *msg, size_t len);

/** Seal frame: encrypts payload and appends 8-byte authentication tag.
 *  Returns total output length (len + DG_CRYPTO_TAG_LEN), or 0 on error. */
size_t dg_crypto_seal(const dg_crypto_ctx_t *ctx,
                      uint64_t seq,
                      uint8_t src_node,
                      const uint8_t *plain,
                      size_t len,
                      uint8_t *out,
                      size_t out_cap);

/** Open frame: constant-time verifies 8-byte tag and decrypts payload.
 *  Returns plaintext length, or -1 on tamper / bad length. */
int dg_crypto_open(const dg_crypto_ctx_t *ctx,
                   uint64_t seq,
                   uint8_t src_node,
                   const uint8_t *sealed,
                   size_t sealed_len,
                   uint8_t *plain_out,
                   size_t plain_cap);

/** Reset anti-replay window. */
void dg_replay_init(dg_replay_window_t *w);

/** Check & commit sequence number against 64-packet anti-replay window.
 *  Returns 1 if fresh & accepted, 0 if replay or too old. */
int dg_replay_check_and_update(dg_replay_window_t *w, uint64_t seq);

/** Constant-time byte compare (returns 0 if equal). */
int dg_ct_memcmp(const uint8_t *a, const uint8_t *b, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* DINGRID_CRYPTO_H */
