/*
 * DinGrid — Static Binary Telemetry Ring Buffer & CRC-8 Framing
 * Pure C99, zero heap allocation.
 */
#include "dingrid/dg_log.h"
#include <string.h>

void dg_log_init(dg_log_ring_t *ring) {
    if (ring == NULL) return;
    memset(ring, 0, sizeof(*ring));
}

void dg_log_push(dg_log_ring_t *ring, const dg_bin_log_t *entry) {
    if (ring == NULL || entry == NULL) return;
    ring->items[ring->head] = *entry;
    ring->head = (uint16_t)((ring->head + 1U) % DG_LOG_RING_SIZE);
    if (ring->count < DG_LOG_RING_SIZE) ring->count++;
    ring->total_pushed++;
}

uint16_t dg_log_export(const dg_log_ring_t *ring, dg_bin_log_t *out, uint16_t max_items) {
    if (ring == NULL || out == NULL || max_items == 0U || ring->count == 0U) return 0U;

    uint16_t n = (ring->count < max_items) ? ring->count : max_items;
    uint16_t start = (uint16_t)((ring->head + DG_LOG_RING_SIZE - n) % DG_LOG_RING_SIZE);
    for (uint16_t i = 0; i < n; i++) {
        out[i] = ring->items[(start + i) % DG_LOG_RING_SIZE];
    }
    return n;
}

uint8_t dg_log_crc8(const void *data, uint16_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint8_t crc = 0x00U;
    for (uint16_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (uint8_t b = 0; b < 8U; b++) {
            crc = (crc & 0x80U) ? (uint8_t)((crc << 1) ^ 0x07U) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}
