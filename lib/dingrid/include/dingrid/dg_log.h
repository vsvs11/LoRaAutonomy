/*
 * DinGrid — Static Binary Telemetry Ring Buffer & CRC-8 Framing
 */
#ifndef DG_LOG_H
#define DG_LOG_H

#include "dg_types.h"

#ifdef __cplusplus
extern "C" {
#endif

void     dg_log_init(dg_log_ring_t *ring);
void     dg_log_push(dg_log_ring_t *ring, const dg_bin_log_t *entry);
uint16_t dg_log_export(const dg_log_ring_t *ring, dg_bin_log_t *out, uint16_t max_items);
uint8_t  dg_log_crc8(const void *data, uint16_t len);

#ifdef __cplusplus
}
#endif

#endif /* DG_LOG_H */
