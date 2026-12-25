/*
 * Thin adapter bridging LoRaAutonomy firmware <-> standalone DinGrid C99 library.
 * Keeps DinGrid 100% hardware- and OS-independent.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "dingrid/dingrid.h"

void dg_adapter_init(uint8_t node_id);
void dg_adapter_set_enabled(bool enable);
bool dg_adapter_is_enabled(void);
void dg_adapter_reset_weights(void);
void dg_adapter_on_rx(uint8_t peer_id, int rssi_dbm, float snr_db, bool crc_ok);
void dg_adapter_get_stats(dg_stats_t *out);
void dg_adapter_print_status(void);
