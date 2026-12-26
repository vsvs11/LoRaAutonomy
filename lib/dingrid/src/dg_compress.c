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

#include "dingrid/dg_compress.h"
#include <string.h>

/*
 * PackBits RLE encoding:
 *   control byte c in [0..127]  : copy next (c + 1) literal bytes
 *   control byte c in [128..255]: repeat next 1 byte (257 - c) times
 */
static size_t rle_encode_raw(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_cap) {
    size_t i = 0, o = 0;
    while (i < in_len) {
        /* Check for run of >= 3 identical bytes */
        size_t run = 1;
        while (i + run < in_len && in[i + run] == in[i] && run < 129U) {
            run++;
        }
        if (run >= 3U) {
            if (o + 2U > out_cap) return 0;
            out[o++] = (uint8_t)(257U - run);
            out[o++] = in[i];
            i += run;
            continue;
        }
        /* Gather literals up to 128 bytes or next run of >= 3 */
        size_t lit_start = i;
        while (i < in_len && (i - lit_start) < 128U) {
            size_t r = 1;
            while (i + r < in_len && in[i + r] == in[i] && r < 3U) r++;
            if (r >= 3U && i > lit_start) break;
            i++;
        }
        size_t lit_len = i - lit_start;
        if (o + 1U + lit_len > out_cap) return 0;
        out[o++] = (uint8_t)(lit_len - 1U);
        memcpy(out + o, in + lit_start, lit_len);
        o += lit_len;
    }
    return o;
}

size_t dg_compress_encode(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_cap) {
    if (!in || !out || out_cap < in_len + 1U) return 0;
    size_t rle_len = rle_encode_raw(in, in_len, out + 1U, out_cap - 1U);
    if (rle_len > 0 && rle_len < in_len) {
        out[0] = DG_COMP_RLE;
        return rle_len + 1U;
    }
    out[0] = DG_COMP_RAW;
    memcpy(out + 1U, in, in_len);
    return in_len + 1U;
}

int dg_compress_decode(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_cap) {
    if (!in || !out || in_len < 1U) return -1;
    uint8_t mode = in[0];
    size_t i = 1U, o = 0;

    if (mode == DG_COMP_RAW) {
        size_t plen = in_len - 1U;
        if (plen > out_cap) return -1;
        memcpy(out, in + 1U, plen);
        return (int)plen;
    }
    if (mode != DG_COMP_RLE) return -1;

    while (i < in_len) {
        uint8_t ctrl = in[i++];
        if (ctrl < 128U) {
            size_t cnt = (size_t)ctrl + 1U;
            if (i + cnt > in_len || o + cnt > out_cap) return -1;
            memcpy(out + o, in + i, cnt);
            i += cnt;
            o += cnt;
        } else {
            size_t cnt = 257U - (size_t)ctrl;
            if (i >= in_len || o + cnt > out_cap) return -1;
            uint8_t val = in[i++];
            memset(out + o, val, cnt);
            o += cnt;
        }
    }
    return (int)o;
}
