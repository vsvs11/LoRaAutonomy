/*
 * DinGrid — Wire Framing, CRC-16/CCITT, Selective Block-ACK & Replay Window
 * Inspired by IEEE 802.11 Block-ACK, RFC 9000 (QUIC), and CCSDS Space Packet.
 * Pure C99, zero heap allocation.
 */
#ifndef DG_FRAME_H
#define DG_FRAME_H

#include "dg_types.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DG_FRAME_PROTO_VER      2U

typedef enum {
    DG_FT_BEACON = 0,
    DG_FT_DATA   = 1,
    DG_FT_BULK   = 2,
    DG_FT_ACK    = 3,
    DG_FT_META   = 4
} dg_frame_type_t;

#define DG_FF_ACK_REQ           (1U << 0)
#define DG_FF_HAS_META          (1U << 1)
#define DG_FF_URGENT            (1U << 2)
#define DG_FF_LAST_CHUNK        (1U << 3)

/* Compact 12-byte packed MAC header */
typedef struct __attribute__((packed)) {
    uint8_t  ver_type;      /* high 4 = proto ver (2), low 4 = dg_frame_type_t */
    uint8_t  flags;         /* DG_FF_* */
    uint8_t  src_id;
    uint8_t  dst_id;        /* 0xFF = broadcast */
    uint8_t  ttl;
    uint8_t  asn_low;       /* ASN & 0xFF for tight slot alignment check */
    uint16_t seq;           /* 16-bit sequence number */
    uint8_t  payload_len;
    uint8_t  reserved;
    uint16_t fcs_crc16;     /* CRC-16/CCITT-FALSE over header (w/fcs=0) + payload */
} dg_mac_hdr_t;

/* 64-bit sliding-window replay / deduplication + selective Block-ACK tracker */
typedef struct {
    uint16_t win_base;      /* Next expected in-order seq */
    uint64_t bitmap;        /* Bit k = received seq (win_base + k) */
    bool     initialized;
    uint32_t rx_unique;
    uint32_t rx_dup;
    uint32_t rx_too_old;
} dg_sack_win_t;

/* Standard CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) */
uint16_t dg_crc16_ccitt(const void *data, size_t len);
uint16_t dg_frame_compute_fcs(const dg_mac_hdr_t *hdr, const uint8_t *payload);
bool     dg_frame_verify_fcs(const dg_mac_hdr_t *hdr, const uint8_t *payload);

/* Sliding-window replay/dedup & Block-ACK bitmap */
void     dg_sack_init(dg_sack_win_t *w);
/* Returns true if seq is NEW (accepted), false if duplicate or outside window. */
bool     dg_sack_receive(dg_sack_win_t *w, uint16_t seq);
/* Produce compact 16-bit selective-ACK bitmap starting at win_base */
uint16_t dg_sack_build_ack16(const dg_sack_win_t *w, uint16_t *out_base_seq);

#ifdef __cplusplus
}
#endif

#endif /* DG_FRAME_H */
