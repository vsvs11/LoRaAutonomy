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

#include "dingrid/dg_crypto.h"
#include <string.h>

static inline uint32_t rotl32(uint32_t v, int n) {
    return (v << n) | (v >> (32 - n));
}

static inline uint64_t rotl64(uint64_t v, int n) {
    return (v << n) | (v >> (64 - n));
}

static inline uint32_t load32_le(const uint8_t *p) {
    return ((uint32_t)p[0]) |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static inline void store32_le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
    p[2] = (uint8_t)((v >> 16) & 0xFFU);
    p[3] = (uint8_t)((v >> 24) & 0xFFU);
}

static inline uint64_t load64_le(const uint8_t *p) {
    return ((uint64_t)load32_le(p)) | ((uint64_t)load32_le(p + 4) << 32);
}

static inline void store64_le(uint8_t *p, uint64_t v) {
    store32_le(p, (uint32_t)(v & 0xFFFFFFFFULL));
    store32_le(p + 4, (uint32_t)(v >> 32));
}

#define QR(a, b, c, d)            \
    do {                          \
        a += b; d ^= a; d = rotl32(d, 16); \
        c += d; b ^= c; b = rotl32(b, 12); \
        a += b; d ^= a; d = rotl32(d, 8);  \
        c += d; b ^= c; b = rotl32(b, 7);  \
    } while (0)

static void chacha20_block(const uint32_t st[16], uint8_t out[64]) {
    uint32_t w[16];
    for (int i = 0; i < 16; i++) w[i] = st[i];
    for (int i = 0; i < 10; i++) {
        QR(w[0], w[4], w[8],  w[12]);
        QR(w[1], w[5], w[9],  w[13]);
        QR(w[2], w[6], w[10], w[14]);
        QR(w[3], w[7], w[11], w[15]);
        QR(w[0], w[5], w[10], w[15]);
        QR(w[1], w[6], w[11], w[12]);
        QR(w[2], w[7], w[8],  w[13]);
        QR(w[3], w[4], w[9],  w[14]);
    }
    for (int i = 0; i < 16; i++) {
        store32_le(out + i * 4, w[i] + st[i]);
    }
}

void dg_chacha20_xor(const uint8_t key[DG_CRYPTO_KEY_LEN],
                     const uint8_t nonce[DG_CRYPTO_NONCE_LEN],
                     uint32_t counter,
                     const uint8_t *in,
                     uint8_t *out,
                     size_t len) {
    uint32_t st[16];
    st[0]  = 0x61707865UL; /* "expa" */
    st[1]  = 0x3320646EUL; /* "nd 3" */
    st[2]  = 0x79622D32UL; /* "2-by" */
    st[3]  = 0x6B206574UL; /* "te k" */
    for (int i = 0; i < 8; i++) st[4 + i] = load32_le(key + i * 4);
    st[12] = counter;
    st[13] = load32_le(nonce + 0);
    st[14] = load32_le(nonce + 4);
    st[15] = load32_le(nonce + 8);

    uint8_t block[64];
    size_t off = 0;
    while (off < len) {
        chacha20_block(st, block);
        st[12]++;
        size_t chunk = (len - off > 64U) ? 64U : (len - off);
        for (size_t i = 0; i < chunk; i++) {
            out[off + i] = (uint8_t)(in[off + i] ^ block[i]);
        }
        off += chunk;
    }
    memset(block, 0, sizeof(block));
}

#define SIPROUND                  \
    do {                          \
        v0 += v1; v1 = rotl64(v1, 13); v1 ^= v0; v0 = rotl64(v0, 32); \
        v2 += v3; v3 = rotl64(v3, 16); v3 ^= v2;                      \
        v0 += v3; v3 = rotl64(v3, 21); v3 ^= v0;                      \
        v2 += v1; v1 = rotl64(v1, 17); v1 ^= v2; v2 = rotl64(v2, 32); \
    } while (0)

uint64_t dg_siphash24(const uint8_t key[16], const uint8_t *msg, size_t len) {
    uint64_t k0 = load64_le(key);
    uint64_t k1 = load64_le(key + 8);
    uint64_t v0 = 0x736f6d6570736575ULL ^ k0;
    uint64_t v1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t v2 = 0x6c7967656e657261ULL ^ k0;
    uint64_t v3 = 0x7465646279746573ULL ^ k1;

    size_t nblocks = len / 8U;
    for (size_t i = 0; i < nblocks; i++) {
        uint64_t m = load64_le(msg + i * 8U);
        v3 ^= m;
        SIPROUND; SIPROUND;
        v0 ^= m;
    }

    uint64_t b = ((uint64_t)len) << 56;
    const uint8_t *tail = msg + nblocks * 8U;
    switch (len & 7U) {
        case 7: b |= ((uint64_t)tail[6]) << 48; /* fallthrough */
        case 6: b |= ((uint64_t)tail[5]) << 40; /* fallthrough */
        case 5: b |= ((uint64_t)tail[4]) << 32; /* fallthrough */
        case 4: b |= ((uint64_t)tail[3]) << 24; /* fallthrough */
        case 3: b |= ((uint64_t)tail[2]) << 16; /* fallthrough */
        case 2: b |= ((uint64_t)tail[1]) << 8;  /* fallthrough */
        case 1: b |= ((uint64_t)tail[0]);       /* fallthrough */
        case 0: break;
    }
    v3 ^= b;
    SIPROUND; SIPROUND;
    v0 ^= b;
    v2 ^= 0xFFULL;
    SIPROUND; SIPROUND; SIPROUND; SIPROUND;
    return v0 ^ v1 ^ v2 ^ v3;
}

int dg_ct_memcmp(const uint8_t *a, const uint8_t *b, size_t len) {
    uint8_t diff = 0;
    for (size_t i = 0; i < len; i++) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return (int)diff;
}

void dg_crypto_init(dg_crypto_ctx_t *ctx, const uint8_t key[DG_CRYPTO_KEY_LEN]) {
    memcpy(ctx->key, key, DG_CRYPTO_KEY_LEN);
    /* Derive independent 128-bit SipHash key using ChaCha20 domain separation */
    uint8_t zero[16] = {0};
    uint8_t nonce[DG_CRYPTO_NONCE_LEN] = {'D', 'G', 'A', 'U', 'T', 'H', 0, 0, 0, 0, 0, 1};
    dg_chacha20_xor(ctx->key, nonce, 0, zero, ctx->auth_key, sizeof(ctx->auth_key));
}

static void make_nonce(uint64_t seq, uint8_t src_node, uint8_t nonce[DG_CRYPTO_NONCE_LEN]) {
    store64_le(nonce, seq);
    nonce[8]  = src_node;
    nonce[9]  = 0xD6U;
    nonce[10] = 0x47U;
    nonce[11] = 0x02U;
}

size_t dg_crypto_seal(const dg_crypto_ctx_t *ctx,
                      uint64_t seq,
                      uint8_t src_node,
                      const uint8_t *plain,
                      size_t len,
                      uint8_t *out,
                      size_t out_cap) {
    if (!ctx || !plain || !out || out_cap < len + DG_CRYPTO_TAG_LEN) return 0;
    uint8_t nonce[DG_CRYPTO_NONCE_LEN];
    make_nonce(seq, src_node, nonce);
    dg_chacha20_xor(ctx->key, nonce, 1, plain, out, len);
    uint64_t tag = dg_siphash24(ctx->auth_key, out, len) ^ seq ^ ((uint64_t)src_node << 56);
    store64_le(out + len, tag);
    return len + DG_CRYPTO_TAG_LEN;
}

int dg_crypto_open(const dg_crypto_ctx_t *ctx,
                   uint64_t seq,
                   uint8_t src_node,
                   const uint8_t *sealed,
                   size_t sealed_len,
                   uint8_t *plain_out,
                   size_t plain_cap) {
    if (!ctx || !sealed || !plain_out || sealed_len < DG_CRYPTO_TAG_LEN) return -1;
    size_t plen = sealed_len - DG_CRYPTO_TAG_LEN;
    if (plain_cap < plen) return -1;

    uint8_t exp_tag[DG_CRYPTO_TAG_LEN];
    uint64_t tag = dg_siphash24(ctx->auth_key, sealed, plen) ^ seq ^ ((uint64_t)src_node << 56);
    store64_le(exp_tag, tag);
    if (dg_ct_memcmp(exp_tag, sealed + plen, DG_CRYPTO_TAG_LEN) != 0) {
        return -1;
    }

    uint8_t nonce[DG_CRYPTO_NONCE_LEN];
    make_nonce(seq, src_node, nonce);
    dg_chacha20_xor(ctx->key, nonce, 1, sealed, plain_out, plen);
    return (int)plen;
}

void dg_replay_init(dg_replay_window_t *w) {
    if (!w) return;
    w->highest_seq = 0;
    w->bitmap = 0;
    w->initialized = 0;
}

int dg_replay_check_and_update(dg_replay_window_t *w, uint64_t seq) {
    if (!w) return 0;
    if (!w->initialized) {
        w->initialized = 1;
        w->highest_seq = seq;
        w->bitmap = 1ULL;
        return 1;
    }
    if (seq > w->highest_seq) {
        uint64_t shift = seq - w->highest_seq;
        w->bitmap = (shift >= 64ULL) ? 1ULL : ((w->bitmap << shift) | 1ULL);
        w->highest_seq = seq;
        return 1;
    }
    uint64_t diff = w->highest_seq - seq;
    if (diff >= 64ULL) return 0;
    uint64_t mask = 1ULL << diff;
    if (w->bitmap & mask) return 0;
    w->bitmap |= mask;
    return 1;
}
