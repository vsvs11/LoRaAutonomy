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

#ifndef DINGRID_COMPRESS_H
#define DINGRID_COMPRESS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DG_COMP_RAW  0x00U
#define DG_COMP_RLE  0x01U

/**
 * Zero-heap PackBits-style RLE codec optimized for telemetry, SVG bytecode,
 * and quantized grayscale images. Auto-falls back to DG_COMP_RAW if input
 * is incompressible.
 *
 * Output format: [mode:1B][payload...]
 * Returns encoded byte count, or 0 if out_cap is insufficient.
 */
size_t dg_compress_encode(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_cap);

/** Decode frame produced by dg_compress_encode(). Returns decoded size or -1 on error. */
int dg_compress_decode(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* DINGRID_COMPRESS_H */
