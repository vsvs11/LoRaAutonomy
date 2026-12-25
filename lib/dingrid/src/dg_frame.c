/*
 * DinGrid — Wire Framing, CRC-16/CCITT, Selective Block-ACK & Replay Window
 * Pure C99, zero heap allocation.
 */
#include "dingrid/dg_frame.h"
#include <string.h>

uint16_t dg_crc16_ccitt(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint16_t crc = 0xFFFFU;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)p[i] << 8);
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000U) ? (uint16_t)((crc << 1) ^ 0x1021U) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

uint16_t dg_frame_compute_fcs(const dg_mac_hdr_t *hdr, const uint8_t *payload) {
    if (!hdr) return 0U;
    dg_mac_hdr_t tmp = *hdr;
    tmp.fcs_crc16 = 0U;
    uint16_t crc = 0xFFFFU;
    const uint8_t *h = (const uint8_t *)&tmp;
    for (size_t i = 0; i < sizeof(tmp); i++) {
        crc ^= (uint16_t)((uint16_t)h[i] << 8);
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000U) ? (uint16_t)((crc << 1) ^ 0x1021U) : (uint16_t)(crc << 1);
        }
    }
    if (payload && hdr->payload_len > 0U) {
        for (size_t i = 0; i < hdr->payload_len; i++) {
            crc ^= (uint16_t)((uint16_t)payload[i] << 8);
            for (int b = 0; b < 8; b++) {
                crc = (crc & 0x8000U) ? (uint16_t)((crc << 1) ^ 0x1021U) : (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

bool dg_frame_verify_fcs(const dg_mac_hdr_t *hdr, const uint8_t *payload) {
    if (!hdr) return false;
    return dg_frame_compute_fcs(hdr, payload) == hdr->fcs_crc16;
}

void dg_sack_init(dg_sack_win_t *w) {
    if (!w) return;
    memset(w, 0, sizeof(*w));
}

bool dg_sack_receive(dg_sack_win_t *w, uint16_t seq) {
    if (!w) return false;
    if (!w->initialized) {
        w->initialized = true;
        w->win_base = seq;
    }

    int16_t delta = (int16_t)(seq - w->win_base);
    if (delta < 0) {
        w->rx_too_old++;
        return false;
    }
    if (delta >= 64) {
        /* Advance window forward cleanly */
        uint32_t shift = (uint32_t)(delta - 63);
        w->bitmap = (shift >= 64U) ? 0ULL : (w->bitmap >> shift);
        w->win_base = (uint16_t)(w->win_base + shift);
        delta = (int16_t)(seq - w->win_base);
    }

    uint64_t bit = (1ULL << (uint32_t)delta);
    if ((w->bitmap & bit) != 0ULL) {
        w->rx_dup++;
        return false;
    }
    w->bitmap |= bit;
    w->rx_unique++;

    /* Slide contiguous prefix from win_base */
    while ((w->bitmap & 1ULL) != 0ULL) {
        w->bitmap >>= 1;
        w->win_base++;
    }
    return true;
}

uint16_t dg_sack_build_ack16(const dg_sack_win_t *w, uint16_t *out_base_seq) {
    if (!w) {
        if (out_base_seq) *out_base_seq = 0U;
        return 0U;
    }
    if (out_base_seq) *out_base_seq = w->win_base;
    return (uint16_t)(w->bitmap & 0xFFFFU);
}
