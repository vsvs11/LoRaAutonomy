/*
 * DinGrid — Link Metrics (RFC 6550 RPL ETX) & Adaptive Data Rate (LoRaWAN ADR)
 * Pure C99, zero heap allocation.
 */
#ifndef DG_ARQ_H
#define DG_ARQ_H

#include "dg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float    ewma_pdr;          /* Smoothed delivery ratio [0.01..1.0] */
    float    ewma_etx;          /* Expected Transmission Count = 1 / PDR (>= 1.0) */
    float    ewma_snr_db;       /* Smoothed link SNR */
    float    ewma_rtt_ms;       /* Smoothed ARQ round-trip time */
    uint32_t tx_attempts;
    uint32_t tx_acked;
} dg_link_metric_t;

typedef struct {
    uint8_t  sf;                /* 7..12 */
    uint8_t  bw_idx;            /* 7=125 kHz, 8=250 kHz, 9=500 kHz */
    uint8_t  cr_idx;            /* 5=4/5 .. 8=4/8 */
    int8_t   tx_power_dbm;      /* 2..17 dBm */
    float    snr_margin_db;     /* Predicted margin above LoRa demod floor */
} dg_mcs_t;

void dg_link_init(dg_link_metric_t *m);
void dg_link_record_tx(dg_link_metric_t *m, bool acked, uint8_t attempts,
                       float snr_db, float rtt_ms);

/* LoRaWAN-style ADR selector respecting ECO battery mode & link margin */
void dg_adr_select(const dg_link_metric_t *m,
                   uint8_t eco_mode,
                   bool bulk_mode,
                   float required_margin_db,
                   dg_mcs_t *out_mcs);

/* Exponential backoff with deterministic node-ID jitter (ms) */
uint32_t dg_arq_backoff_ms(uint8_t retry_idx, uint8_t node_id, uint32_t superframe_idx);

#ifdef __cplusplus
}
#endif

#endif /* DG_ARQ_H */
