/*
 * LoRaAutonomy — Lightweight Wi-Fi STA + Remote TCP CLI Console (port 2323)
 *
 * Connects on demand (`wifi on`) to the home router configured in
 * gitignored include/wifi_secrets.h so nodes can be placed anywhere without USB.
 * Reuses cli_execute_line() for full parity with UART CLI.
 *
 * Copyright 2026 vsvs11 — Apache License 2.0
 */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void        wifi_cli_handle_cli(char *args);
void        wifi_cli_autostart(void);
bool        wifi_cli_is_up(void);
const char *wifi_cli_get_ip(void);

#ifdef __cplusplus
}
#endif
