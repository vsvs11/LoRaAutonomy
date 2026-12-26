/*
 * LoRaAutonomy — Over-the-Air Firmware Update over 433 MHz LoRa (LoRaOTA)
 *
 * Uses DinGrid v2 framing primitives (CRC-16/CCITT + sliding SACK window),
 * SX127x high-speed BW500/250/125 mode, and ESP-IDF dual-OTA rollback safety.
 *
 * Copyright 2026 vsvs11 — Apache License 2.0
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Call early after boot self-check passes to cancel automatic rollback. */
void lora_ota_confirm_running(void);

/* CLI entry point: ota <status|confirm|tx|rx> ... */
void lora_ota_handle_cli(char *args);

#ifdef __cplusplus
}
#endif
