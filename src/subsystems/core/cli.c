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

#include "esp_rom_sys.h"
#include "subsystems/core/cli.h"
#include "subsystems/core/diag.h"
#include "subsystems/core/watchdog.h"
#include "subsystems/eco/eco.h"
#include "subsystems/hard/hard.h"
#include "subsystems/lora_tdma/mesh.h"
#include "subsystems/lora_tdma/tdma.h"
#include "subsystems/lora_ota/lora_ota.h"
#include "subsystems/lora_xfer/lora_xfer.h"
#include "subsystems/shell/os_shell.h"
#include "subsystems/net/wifi_cli.h"
#include "subsystems/dingrid_adapter/dg_adapter.h"
#include "drivers/i2c_bus.h"
#include "drivers/sx127x.h"
#include "drivers/ds3231.h"
#include "kernel.h"
#include "config.h"

#include "driver/uart.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static void cli_print_help(void) {
    printf("\r\n=== LoRaAutonomy v%s Beta UART CLI ===\r\n", LORA_AUTONOMY_VERSION);
    printf("  help                       - Show this command reference\r\n");
    printf("  status                     - Full system dashboard (heap, mesh, eco, sensors)\r\n");
    printf("  tasks                      - Kernel task table & stack high-water marks\r\n");
    printf("  mesh                       - D-TDMA state, slot bitmap, and RF counters\r\n");
    printf("  peers                      - List discovered mesh nodes (up to 16)\r\n");
    printf("  send <id|all> <text>       - Queue mesh text message (with multi-hop relay)\r\n");
    printf("  cmd <id|all> <command>     - Execute CLI command remotely over LoRa\r\n");
    printf("  eco                        - Battery telemetry & power-rail arbiter state\r\n");
    printf("  eco mode <auto|normal|save|crit> - Override or restore ECO power policy\r\n");
    printf("  gps <on|off|sync|status>   - Control GNSS power lease via ECO arbiter\r\n");
    printf("  rtc                        - Read DS3231 UTC time & die temperature\r\n");
    printf("  rtc set YYYY-MM-DD HH:MM:SS- Manually set DS3231 UTC clock\r\n");
    printf("  lora                       - Show SX127x RF configuration\r\n");
    printf("  lora power <2..17>         - Set SX127x TX power in dBm live\r\n");
    printf("  lora sf <7..12>            - Set LoRa Spreading Factor live\r\n");
    printf("  node id <1..254>           - Override runtime node ID and re-discover\r\n");
    printf("  log <0..4>                 - Set log level (0=none 1=err 2=warn 3=info 4=dbg)\r\n");
    printf("  events                     - Dump diagnostic system event ring buffer\r\n");
    printf("  i2c scan                   - Scan shared I2C0 bus for active devices\r\n");
    printf("  xfer <cmd>                 - Built-in transfer utility (status|cfg|ping|text|listen|bench)\r\n");
    printf("  lora hop <on|off|status>   - Dynamic D-FTDMA channel hopping (4 clean channels)\r\n");
    printf("  lora freq <khz>            - Set base radio frequency live (e.g. 433875)\r\n");
    os_shell_print_help();
    printf("  reboot                     - Restart ESP32 cleanly\r\n");
}

static void cmd_status(void) {
    eco_telemetry_t  eco  = {0};
    hard_telemetry_t hard = {0};
    mesh_status_t    mesh = {0};
    diag_counters_t  cnt  = {0};

    eco_get_telemetry(&eco);
    hard_get_telemetry(&hard);
    mesh_get_status(&mesh);
    diag_get_counters(&cnt);

    uint32_t up_s = (uint32_t)(esp_timer_get_time() / 1000000LL);
    printf("\r\n--- SYSTEM STATUS [%s v%s] ---\r\n", BOARD_NAME, LORA_AUTONOMY_VERSION);
    printf("Uptime: %lu s | Reset: %s | Heap: %lu B (min %lu B)\r\n",
           (unsigned long)up_s, diag_reset_reason_str(),
           (unsigned long)esp_get_free_heap_size(),
           (unsigned long)esp_get_minimum_free_heap_size());
    printf("Mesh  : State=%s | NodeID=%u | Master=%u | Slot=%u/%u | Cluster=%u | RF=%s\r\n",
           mesh_state_str(mesh.state), mesh.node_id, mesh.master_id,
           mesh.my_slot, mesh.max_slots, mesh.cluster_size,
           mesh.rf_suspended ? "SUSPENDED" : "ACTIVE");
    printf("ECO   : Mode=%s | Rail=%s | BQ=%s | %u mV | %d mA | SoC=%u%%\r\n",
           eco_mode_str(eco.mode), eco_rail_str(eco.rail_state),
           eco.bq_online ? "OK" : "OFFLINE",
           eco.voltage_mv, eco.current_avg_ma, eco.soc_percent);
    printf("HARD  : RTC=%s (%04u-%02u-%02u %02u:%02u:%02u) | GPS=%s (fix=%d sats=%u pps=%d)\r\n",
           hard.rtc_online ? "OK" : "ERR",
           hard.rtc_time.year, hard.rtc_time.month, hard.rtc_time.date,
           hard.rtc_time.hours, hard.rtc_time.minutes, hard.rtc_time.seconds,
           hard.gps_powered ? "ON" : "OFF",
           hard.gps_fix_valid ? 1 : 0, hard.sats_used, hard.pps_locked ? 1 : 0);
    printf("Temp  : DS18B20=%s (%.1f C) | RTC=%.1f C | FaultMask=0x%02X\r\n",
           hard.ds18b20_online ? "OK" : "NONE",
           hard.ext_temp_deci_c * 0.1f, hard.rtc_temp_deci_c * 0.1f, hard.fault_mask);
    printf("Diag  : TX=%lu/%lu RX=%lu CRC(HW=%lu SW=%lu) Coll=%lu Merge=%lu Relay=%lu WDT=%lu\r\n",
           (unsigned long)cnt.sx_tx_ok, (unsigned long)cnt.sx_tx_err,
           (unsigned long)cnt.sx_rx_ok, (unsigned long)cnt.sx_crc_hw_err,
           (unsigned long)cnt.sx_crc_sw_err, (unsigned long)cnt.mesh_collisions,
           (unsigned long)cnt.mesh_merges, (unsigned long)cnt.mesh_relays,
           (unsigned long)cnt.wdt_timeouts);
}

static void cmd_tasks(void) {
    kernel_task_info_t list[TASKS_MAX];
    int n = kernel_get_tasks(list, TASKS_MAX);
    static const char *subsys_names[] = {"CORE", "TDMA", "ECO", "HARD"};

    printf("\r\n%-12s %-6s %-4s %-8s %-10s\r\n", "TASK", "SUBSYS", "PRIO", "STACK", "FREE_HWM");
    printf("--------------------------------------------\r\n");
    for (int i = 0; i < n; i++) {
        const char *sname = ((int)list[i].subsys_id < 4) ? subsys_names[list[i].subsys_id] : "?";
        printf("%-12s %-6s %-4u %-8lu %-10lu\r\n",
               list[i].name, sname, (unsigned)list[i].priority,
               (unsigned long)list[i].stack_bytes,
               (unsigned long)list[i].stack_hwm_bytes);
    }
    printf("Watchdog active mask: 0x%02lx (ages ms: CORE=%lu TDMA=%lu ECO=%lu HARD=%lu)\r\n",
           (unsigned long)watchdog_get_mask(),
           (unsigned long)watchdog_get_age_ms(0),
           (unsigned long)watchdog_get_age_ms(1),
           (unsigned long)watchdog_get_age_ms(2),
           (unsigned long)watchdog_get_age_ms(3));
}

static void cmd_mesh(void) {
    mesh_status_t m = {0};
    diag_counters_t c = {0};
    mesh_get_status(&m);
    diag_get_counters(&c);

    char bits[17];
    for (int i = 0; i < 16; i++) {
        bits[i] = (m.slot_bitmap & (1U << i)) ? '1' : '.';
    }
    bits[16] = '\0';

    printf("\r\n--- D-TDMA MESH STATUS ---\r\n");
    printf("State       : %s (RF %s)\r\n", mesh_state_str(m.state), m.rf_suspended ? "SUSPENDED" : "ACTIVE");
    printf("Node ID     : %u (0x%02X)\r\n", m.node_id, m.node_id);
    printf("Master ID   : %u (0x%02X)\r\n", m.master_id, m.master_id);
    printf("My Slot     : %u / %u (cur=%lu)\r\n", m.my_slot, m.max_slots, (unsigned long)m.current_slot);
    printf("Cluster Size: %u nodes\r\n", m.cluster_size);
    printf("Slot Bitmap : 0x%04X [0..15: %s]\r\n", m.slot_bitmap, bits);
    printf("Counters    : TX=%lu RX=%lu Relay=%lu Collisions=%lu Merges=%lu CRC_Err=%lu\r\n",
           (unsigned long)c.sx_tx_ok, (unsigned long)c.sx_rx_ok,
           (unsigned long)c.mesh_relays, (unsigned long)c.mesh_collisions,
           (unsigned long)c.mesh_merges, (unsigned long)(c.sx_crc_hw_err + c.sx_crc_sw_err));
}

static void cmd_peers(void) {
    mesh_peer_t peers[MESH_MAX_PEERS];
    int count = mesh_get_peers(peers, MESH_MAX_PEERS);
    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);

    printf("\r\n%-5s %-4s %-5s %-6s %-6s %-4s %-6s %-4s %-5s %-6s\r\n",
           "NODE", "SLOT", "RSSI", "SNR", "VBAT", "SOC", "TEMP", "SAT", "HOPS", "AGE_S");
    printf("----------------------------------------------------------------\r\n");
    if (count == 0) {
        printf("(no active peers discovered yet)\r\n");
        return;
    }
    for (int i = 0; i < count; i++) {
        uint32_t age_s = (now_ms >= peers[i].last_seen_ms) ? ((now_ms - peers[i].last_seen_ms) / 1000U) : 0;
        printf("%-5u %-4u %-5d %-6.1f %-6u %-4u %-6.1f %-4u %-5u %-6lu\r\n",
               peers[i].node_id, peers[i].slot_idx, peers[i].rssi, peers[i].snr,
               peers[i].voltage_mv, peers[i].soc_percent,
               peers[i].temp_deci_c * 0.1f, peers[i].sats_used,
               peers[i].hops, (unsigned long)age_s);
    }
}

static void cmd_eco(char *args) {
    if (args != NULL && strncmp(args, "mode ", 5) == 0) {
        const char *m = args + 5;
        if (strcmp(m, "auto") == 0)        eco_set_override(ECO_OVERRIDE_AUTO);
        else if (strcmp(m, "normal") == 0) eco_set_override(ECO_OVERRIDE_NORMAL);
        else if (strcmp(m, "save") == 0)   eco_set_override(ECO_OVERRIDE_POWER_SAVE);
        else if (strcmp(m, "crit") == 0)   eco_set_override(ECO_OVERRIDE_CRITICAL);
        else { printf("Usage: eco mode <auto|normal|save|crit>\r\n"); return; }
        printf("ECO policy override applied: %s\r\n", m);
        return;
    }

    eco_telemetry_t e = {0};
    eco_get_telemetry(&e);
    printf("\r\n--- ECO POWER ARBITER ---\r\n");
    printf("Mode      : %s (override=%d)\r\n", eco_mode_str(e.mode), (int)eco_get_override());
    printf("Rail State: %s (GNSS lease=%s)\r\n", eco_rail_str(e.rail_state),
           e.gnss_lease_active ? "ACTIVE" : "IDLE");
    printf("BQ27441   : %s | V=%u mV | I=%d mA | P=%d mW | SoC=%u%% | SoH=%u%%\r\n",
           e.bq_online ? "ONLINE" : "BENCH_FALLBACK",
           e.voltage_mv, e.current_avg_ma, e.power_avg_mw, e.soc_percent, e.soh_percent);
    printf("Capacity  : %u / %u mAh | BatTemp=%.1f C | Flags=0x%04X\r\n",
           e.rem_capacity_mah, e.full_capacity_mah, e.temp_bat_deci_c * 0.1f, e.bq_flags);
}

static void cmd_gps(char *args) {
    if (args == NULL || strcmp(args, "status") == 0) {
        hard_telemetry_t h = {0};
        hard_get_telemetry(&h);
        printf("GPS: rail=%s | fix=%s | sats=%u | lat=%.6f lon=%.6f | pps=%s (drift=%.2f ppm)\r\n",
               h.gps_powered ? "ON" : "OFF",
               h.gps_fix_valid ? "VALID" : "NO_FIX",
               h.sats_used,
               (double)h.lat_scaled / 1e6, (double)h.lon_scaled / 1e6,
               h.pps_locked ? "LOCKED" : "NONE", h.pps_drift_ppm);
    } else if (strcmp(args, "sync") == 0) {
        eco_request_gnss_sync();
        printf("Requested safe GNSS->RTC sync window via ECO arbiter.\r\n");
    } else if (strcmp(args, "on") == 0) {
        eco_set_manual_gnss(true);
        printf("Manual GNSS lease requested (RF suspended while active on v1.0.0 LDO).\r\n");
    } else if (strcmp(args, "off") == 0) {
        eco_set_manual_gnss(false);
        printf("Manual GNSS lease released; RF resumed.\r\n");
    } else {
        printf("Usage: gps <on|off|sync|status>\r\n");
    }
}

static void cmd_rtc(char *args) {
    if (args != NULL && strncmp(args, "set ", 4) == 0) {
        int y, mo, d, hh, mm, ss;
        if (sscanf(args + 4, "%d-%d-%d %d:%d:%d", &y, &mo, &d, &hh, &mm, &ss) == 6) {
            ds3231_time_t t = {
                .seconds = (uint8_t)ss, .minutes = (uint8_t)mm, .hours = (uint8_t)hh,
                .day = 1, .date = (uint8_t)d, .month = (uint8_t)mo, .year = (uint16_t)y
            };
            if (hard_set_rtc_time(&t) == 0) {
                printf("DS3231 updated to %04u-%02u-%02u %02u:%02u:%02u UTC\r\n",
                       t.year, t.month, t.date, t.hours, t.minutes, t.seconds);
            } else {
                printf("Failed to write DS3231 (check I2C bus).\r\n");
            }
        } else {
            printf("Usage: rtc set YYYY-MM-DD HH:MM:SS\r\n");
        }
        return;
    }

    hard_telemetry_t h = {0};
    hard_get_telemetry(&h);
    printf("RTC: %s | %04u-%02u-%02u %02u:%02u:%02u UTC | DieTemp=%.1f C | OSF=%d\r\n",
           h.rtc_online ? "ONLINE" : "OFFLINE",
           h.rtc_time.year, h.rtc_time.month, h.rtc_time.date,
           h.rtc_time.hours, h.rtc_time.minutes, h.rtc_time.seconds,
           h.rtc_temp_deci_c * 0.1f,
           (h.fault_mask & HARD_FAULT_RTC_OSF) ? 1 : 0);
}

static void cmd_lora(char *args) {
    if (args == NULL) {
        printf("SX127x: init=%s | freq=%d MHz | SF=%d | BW=125kHz | TX_PWR=%d dBm | RF=%s\r\n",
               lora_is_initialized() ? "YES" : "NO",
               SX_DEFAULT_FREQ_MHZ, lora_get_sf(), lora_get_tx_power(),
               tdma_is_rf_suspended() ? "SUSPENDED" : "ACTIVE");
        return;
    }
    if (strncmp(args, "power ", 6) == 0) {
        int dbm = atoi(args + 6);
        if (tdma_set_tx_power(dbm) == 0) {
            printf("SX127x TX power set to %d dBm\r\n", lora_get_tx_power());
        } else {
            printf("Invalid TX power (range 2..17 dBm) or radio not initialized.\r\n");
        }
    } else if (strncmp(args, "sf ", 3) == 0) {
        int sf = atoi(args + 3);
        if (tdma_set_sf(sf) == 0) {
            printf("SX127x Spreading Factor set to SF%d\r\n", lora_get_sf());
        } else {
            printf("Invalid SF (range 7..12) or radio not initialized.\r\n");
        }
    } else {
        printf("Usage: lora | lora power <2..17> | lora sf <7..12>\r\n");
    }
}

static void cmd_send(char *args) {
    if (args == NULL) {
        printf("Usage: send <id|all> <message text>\r\n");
        return;
    }
    char *space = strchr(args, ' ');
    if (space == NULL || *(space + 1) == '\0') {
        printf("Usage: send <id|all> <message text>\r\n");
        return;
    }
    *space = '\0';
    const char *text = space + 1;
    uint8_t dest = 0xFF;
    if (strcmp(args, "all") != 0 && strcmp(args, "*") != 0) {
        int v = atoi(args);
        if (v < 1 || v > 254) {
            printf("Destination must be 1..254 or 'all'.\r\n");
            return;
        }
        dest = (uint8_t)v;
    }

    if (mesh_queue_text_msg(dest, text) == 0) {
        printf("Queued message to %s: \"%s\"\r\n", (dest == 0xFF) ? "ALL" : args, text);
    } else {
        printf("Failed to queue message (TX queue full or text too long).\r\n");
    }
}

static void cmd_remote(char *args) {
    if (args == NULL) {
        printf("Usage: cmd <id|all> <cli command>\r\n");
        return;
    }
    char *space = strchr(args, ' ');
    if (space == NULL || *(space + 1) == '\0') {
        printf("Usage: cmd <id|all> <cli command>\r\n");
        return;
    }
    *space = '\0';
    const char *rcmd = space + 1;
    uint8_t dest = 0xFF;
    if (strcmp(args, "all") != 0 && strcmp(args, "*") != 0) {
        int v = atoi(args);
        if (v < 1 || v > 254) {
            printf("Destination must be 1..254 or 'all'.\r\n");
            return;
        }
        dest = (uint8_t)v;
    }
    if (mesh_queue_cmd(dest, rcmd) == 0) {
        printf("Queued remote LoRa CMD to %s: \"%s\"\r\n", (dest == 0xFF) ? "ALL" : args, rcmd);
    } else {
        printf("Failed to queue remote CMD (TX queue full).\r\n");
    }
}

void cli_execute_line(char *line);

static void rcmd_exec_task(void *pv) {
    (void)pv;
    uint8_t sender = 0;
    char cmd_buf[LORA_MAX_MSG_LEN + 1];
    char resp_buf[LORA_MAX_MSG_LEN + 1];
    for (;;) {
        if (mesh_take_pending_cmd(&sender, cmd_buf, sizeof(cmd_buf))) {
            /* Guard against infinite broadcast loops */
            if (strncmp(cmd_buf, "cmd ", 4) == 0) {
                mesh_queue_cmd_resp(sender, "ERR:nested cmd blocked");
                continue;
            }
            /* Save command prefix before cli_execute_line mutates spaces */
            char cmd_copy[24];
            strncpy(cmd_copy, cmd_buf, sizeof(cmd_copy) - 1);
            cmd_copy[sizeof(cmd_copy) - 1] = '\0';

            printf("\r\n[RCMD from %u] %s\r\n", sender, cmd_buf);
            cli_execute_line(cmd_buf);

            /* Reply with compact live summary */
            mesh_status_t ms = {0};
            mesh_get_status(&ms);
            snprintf(resp_buf, sizeof(resp_buf), "OK:%s|s=%u|c=%u|w=%s|h=%lu",
                     cmd_copy, ms.my_slot, ms.cluster_size,
                     wifi_cli_is_up() ? wifi_cli_get_ip() : "off",
                     (unsigned long)esp_get_free_heap_size());
            mesh_queue_cmd_resp(sender, resp_buf);
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

static void cmd_i2c_scan(void) {
    printf("\r\nScanning I2C0 (SDA=%d, SCL=%d)...\r\n", I2C_SDA_NUM, I2C_SCL_NUM);
    int found = 0;
    for (uint8_t addr = 0x03; addr <= 0x77; addr++) {
        if (i2c_bus_probe(addr)) {
            const char *hint = "";
            if (addr == 0x55) hint = " (BQ27441-G1 Fuel Gauge)";
            else if (addr == 0x68) hint = " (DS3231 RTC)";
            printf("  Found 0x%02X%s\r\n", addr, hint);
            found++;
        }
    }
    printf("Scan complete: %d device(s) found (bus errors=%lu).\r\n",
           found, (unsigned long)i2c_bus_get_err_count());
}

static void cmd_events(void) {
    diag_event_t ev[DIAG_EVENT_MAX];
    int n = diag_get_events(ev, DIAG_EVENT_MAX);
    printf("\r\n--- SYSTEM EVENT LOG (%d) ---\r\n", n);
    for (int i = 0; i < n; i++) {
        printf("[%8lu ms] %-8s | %s\r\n",
               (unsigned long)ev[i].uptime_ms, ev[i].tag, ev[i].msg);
    }
}

void cli_execute_line(char *line) {
    while (*line && isspace((unsigned char)*line)) line++;
    size_t len = strlen(line);
    while (len > 0 && isspace((unsigned char)line[len - 1])) {
        line[--len] = '\0';
    }
    if (len == 0) return;

    char *args = strchr(line, ' ');
    if (args != NULL) {
        *args = '\0';
        args++;
        while (*args && isspace((unsigned char)*args)) args++;
        if (*args == '\0') args = NULL;
    }

    if (strcmp(line, "help") == 0 || strcmp(line, "?") == 0) {
        cli_print_help();
    } else if (strcmp(line, "status") == 0) {
        cmd_status();
    } else if (strcmp(line, "tasks") == 0) {
        cmd_tasks();
    } else if (strcmp(line, "mesh") == 0) {
        cmd_mesh();
    } else if (strcmp(line, "peers") == 0) {
        cmd_peers();
    } else if (strcmp(line, "send") == 0) {
        cmd_send(args);
    } else if (strcmp(line, "cmd") == 0) {
        cmd_remote(args);
    } else if (strcmp(line, "eco") == 0) {
        cmd_eco(args);
    } else if (strcmp(line, "gps") == 0) {
        cmd_gps(args);
    } else if (strcmp(line, "rtc") == 0) {
        cmd_rtc(args);
    } else if (strcmp(line, "lora") == 0) {
        if (args && strncmp(args, "hop", 3) == 0) {
            if (strstr(args, "on")) {
                tdma_set_hopping(true);
                printf("D-FTDMA hopping ENABLED (433.125/433.875/434.000/434.125 MHz).\r\n");
            } else if (strstr(args, "off")) {
                tdma_set_hopping(false);
                printf("D-FTDMA hopping DISABLED (fixed 433.125 MHz).\r\n");
            } else {
                printf("D-FTDMA hop=%s ch=%u hops=%lu freq=%lu Hz\r\n",
                       tdma_is_hopping() ? "ON" : "OFF",
                       tdma_get_hop_channel(),
                       (unsigned long)tdma_get_hop_count(),
                       (unsigned long)lora_get_freq_hz());
            }
        } else if (args && strncmp(args, "freq ", 5) == 0) {
            unsigned long fk = strtoul(args + 5, NULL, 10);
            if (fk >= 410000UL && fk <= 525000UL) {
                tdma_set_hopping(false);
                tdma_set_freq_khz((uint32_t)fk);
                printf("Base frequency -> %lu kHz (hopping disabled).\r\n", fk);
            } else {
                printf("Usage: lora freq <410000..525000>\r\n");
            }
        } else {
            cmd_lora(args);
        }
    } else if (strcmp(line, "node") == 0) {
        if (args && strncmp(args, "id ", 3) == 0) {
            int id = atoi(args + 3);
            if (id >= 1 && id <= 254) {
                mesh_set_node_id((uint8_t)id);
                printf("Node ID updated to %d; re-entering discovery.\r\n", id);
            } else {
                printf("Node ID must be in range 1..254.\r\n");
            }
        } else {
            printf("Usage: node id <1..254>\r\n");
        }
    } else if (strcmp(line, "log") == 0) {
        if (args) {
            int lvl = atoi(args);
            if (lvl >= 0 && lvl <= 4) {
                esp_log_level_set("*", (esp_log_level_t)lvl);
                printf("Global log level set to %d.\r\n", lvl);
            } else {
                printf("Usage: log <0..4> (0=none, 1=err, 2=warn, 3=info, 4=debug)\r\n");
            }
        } else {
            printf("Usage: log <0..4>\r\n");
        }
    } else if (strcmp(line, "events") == 0) {
        cmd_events();
    } else if (strcmp(line, "dingrid") == 0 || strcmp(line, "dg") == 0) {
        dg_adapter_handle_cli(args);
    } else if (strcmp(line, "ota") == 0) {
        lora_ota_handle_cli(args);
    } else if (strcmp(line, "wifi") == 0) {
        wifi_cli_handle_cli(args);
    } else if (strcmp(line, "reg") == 0) {
        if (!lora_is_initialized()) {
            printf("SX127x not initialized.\r\n");
        } else if (args && strcmp(args, "dump") == 0) {
            static const uint8_t regs[] = {
                0x01, 0x06, 0x07, 0x08, 0x09, 0x0C, 0x10, 0x12,
                0x13, 0x19, 0x1A, 0x1D, 0x1E, 0x22, 0x26, 0x39, 0x40, 0x42
            };
            printf("\r\n--- SX127x KEY REGS ---\r\n");
            for (size_t i = 0; i < sizeof(regs); i++) {
                printf("0x%02X=0x%02X%s", regs[i], (unsigned)lora_reg_read(regs[i]),
                       ((i + 1) % 6 == 0) ? "\r\n" : "  ");
            }
            printf("\r\n");
        } else if (args && strncmp(args, "r ", 2) == 0) {
            unsigned r = 0;
            if (sscanf(args + 2, "%x", &r) == 1 && r <= 0x7F) {
                unsigned val = (unsigned)lora_reg_read((int)r);
                printf("REG[0x%02X] = 0x%02X (%u)\r\n", r, val, val);
            } else {
                printf("Usage: reg r <hex_addr>\r\n");
            }
        } else if (args && strncmp(args, "w ", 2) == 0) {
            unsigned r = 0, v = 0;
            if (sscanf(args + 2, "%x %x", &r, &v) == 2 && r <= 0x7F && v <= 0xFF) {
                lora_reg_write((int)r, (int)v);
                printf("REG[0x%02X] <- 0x%02X (readback=0x%02X)\r\n", r, v, (unsigned)lora_reg_read((int)r));
            } else {
                printf("Usage: reg w <hex_addr> <hex_val>\r\n");
            }
        } else {
            printf("Usage: reg dump | reg r <hex> | reg w <hex> <hex>\r\n");
        }
    } else if (strcmp(line, "i2c") == 0) {
        if (args && strcmp(args, "scan") == 0) cmd_i2c_scan();
        else printf("Usage: i2c scan\r\n");
    } else if (strcmp(line, "bulk") == 0) {
        if (!lora_is_initialized() || args == NULL) {
            printf("Usage: bulk <tx|rx> <total_bytes> [pwr_dbm=10] [bw=500|250|125]\r\n");
            return;
        }
        char mode[8] = {0};
        unsigned total_bytes = 0;
        int pwr = 10, bw = 500;
        int parsed = sscanf(args, "%7s %u %d %d", mode, &total_bytes, &pwr, &bw);
        if (parsed < 2 || total_bytes == 0 || (strcmp(mode, "tx") != 0 && strcmp(mode, "rx") != 0)) {
            printf("Usage: bulk <tx|rx> <total_bytes> [pwr_dbm=10] [bw=500|250|125]\r\n");
            return;
        }
        if (pwr < 2) pwr = 2;
        if (pwr > 17) pwr = 17;
        uint8_t mc1 = (bw == 500) ? 0x92U : ((bw == 250) ? 0x82U : 0x72U);

        const int CHUNK_MAX = 200;
        unsigned total_chunks = (total_bytes + CHUNK_MAX - 1U) / CHUNK_MAX;
        uint8_t saved_mc1 = (uint8_t)lora_reg_read(0x1D);
        uint8_t saved_mc2 = (uint8_t)lora_reg_read(0x1E);
        uint8_t saved_pre = (uint8_t)lora_reg_read(0x21);
        int saved_pwr = lora_get_tx_power();
        esp_log_level_set("*", ESP_LOG_NONE);

        tdma_set_rf_suspend(true);
        lora_idle();
        lora_reg_write(0x1D, mc1);
        lora_reg_write(0x1E, 0x74);
        lora_reg_write(0x21, 0x06);
        lora_set_tx_power(pwr);

        if (strcmp(mode, "tx") == 0) {
            printf("BULK_TX_READY chunks=%u bytes=%u pwr=%d bw=%d\n", total_chunks, total_bytes, pwr, bw);
            fflush(stdout);
            int64_t t_start = esp_timer_get_time();
            unsigned ok_cnt = 0, fail_cnt = 0, total_retries = 0;
            uint8_t pkt[205];
            uint8_t ack[16];
            for (unsigned seq = 0; seq < total_chunks; seq++) {
                unsigned rem = total_bytes - seq * CHUNK_MAX;
                int clen = (rem > (unsigned)CHUNK_MAX) ? CHUNK_MAX : (int)rem;
                int got = 0;
                while (got < clen) {
                    int r = uart_read_bytes(CLI_UART_PORT, pkt + 5 + got, clen - got, pdMS_TO_TICKS(10000));
                    if (r <= 0) break;
                    got += r;
                }
                if (got != clen) {
                    printf("BULK_TX_ERR uart_timeout seq=%u got=%d/%d\n", seq, got, clen);
                    fail_cnt++;
                    break;
                }
                pkt[0] = 0xB5U;
                pkt[1] = (uint8_t)(seq & 0xFFU);
                pkt[2] = (uint8_t)((seq >> 8) & 0xFFU);
                pkt[3] = (uint8_t)clen;
                pkt[4] = (seq == total_chunks - 1U) ? 0x01U : 0x00U;

                int64_t t0 = esp_timer_get_time();
                int ack_ok = 0, tries = 0, ack_rssi = 0, ack_snr_q10 = 0;
                for (tries = 0; tries < 8; tries++) {
                    lora_send_packet(pkt, 5 + clen);
                    lora_start_rx_continuous();
                    int64_t wait_end = esp_timer_get_time() + 260000LL;
                    while (esp_timer_get_time() < wait_end) {
                        int rl = lora_receive_packet(ack, sizeof(ack));
                        if (rl == 3 && ack[0] == 0xACU &&
                            ack[1] == pkt[1] && ack[2] == pkt[2]) {
                            ack_rssi = lora_packet_rssi();
                            ack_snr_q10 = (int)(lora_packet_snr() * 10.0f);
                            ack_ok = 1;
                            break;
                        }
                        vTaskDelay(1);
                    }
                    if (ack_ok) break;
                    total_retries++;
                }
                int dt_ms = (int)((esp_timer_get_time() - t0) / 1000LL);
                if (ack_ok) ok_cnt++;
                else fail_cnt++;
                printf("TX %u %d %d %d %d %d\n", seq, clen, tries, ack_rssi, ack_snr_q10, dt_ms);
                fflush(stdout);
                if (!ack_ok) break;
            }
            int tot_ms = (int)((esp_timer_get_time() - t_start) / 1000LL);
            printf("BULK_TX_DONE ok=%u fail=%u retries=%u ms=%d\n", ok_cnt, fail_cnt, total_retries, tot_ms);
            fflush(stdout);
        } else {
            printf("BULK_RX_READY chunks=%u bytes=%u pwr=%d bw=%d\n", total_chunks, total_bytes, pwr, bw);
            fflush(stdout);
            lora_start_rx_continuous();
            uint8_t pkt[255];
            uint8_t ack[3] = {0xACU, 0, 0};
            unsigned expected_seq = 0, rx_bytes = 0, crc_err = 0, dup_cnt = 0;
            int64_t last_rx = esp_timer_get_time();
            int64_t t_start = last_rx;
            static const char hex[] = "0123456789abcdef";
            char hexbuf[404];
            while (expected_seq < total_chunks) {
                if ((esp_timer_get_time() - last_rx) > 25000000LL) break;
                int rl = lora_receive_packet(pkt, sizeof(pkt));
                if (rl < 0) {
                    crc_err++;
                    last_rx = esp_timer_get_time();
                    continue;
                }
                if (rl == 0) {
                    vTaskDelay(1);
                    continue;
                }
                if (rl < 5 || pkt[0] != 0xB5U) continue;
                unsigned seq = (unsigned)pkt[1] | ((unsigned)pkt[2] << 8);
                int clen = pkt[3];
                if (rl != 5 + clen || clen <= 0 || clen > CHUNK_MAX) continue;
                int rssi = lora_packet_rssi();
                int snr_q10 = (int)(lora_packet_snr() * 10.0f);
                last_rx = esp_timer_get_time();
                ack[1] = pkt[1];
                ack[2] = pkt[2];
                lora_send_packet(ack, 3);
                lora_start_rx_continuous();
                if (seq == expected_seq) {
                    uint8_t ucrc = 0;
                    for (int i = 0; i < clen; i++) {
                        uint8_t b = pkt[5 + i];
                        ucrc ^= b;
                        for (int k = 0; k < 8; k++) {
                            ucrc = (ucrc & 0x80U) ? (uint8_t)((ucrc << 1) ^ 0x07U) : (uint8_t)(ucrc << 1);
                        }
                        hexbuf[i * 2]     = hex[(b >> 4) & 0x0F];
                        hexbuf[i * 2 + 1] = hex[b & 0x0F];
                    }
                    hexbuf[clen * 2] = '\0';
                    /* Reliable UART handoff with CRC-8 + K/R ACK from host */
                    for (int u_try = 0; u_try < 20; u_try++) {
                        uart_flush_input(CLI_UART_PORT);
                        printf("B%04x:%02x:%02x:%d:%d:%s\n", seq, clen, ucrc, rssi, snr_q10, hexbuf);
                        fflush(stdout);
                        uint8_t uack = 0;
                        int ur = uart_read_bytes(CLI_UART_PORT, &uack, 1, pdMS_TO_TICKS(250));
                        if (ur == 1 && uack == 'K') break;
                    }
                    rx_bytes += (unsigned)clen;
                    expected_seq++;
                } else if (seq < expected_seq) {
                    dup_cnt++;
                }
            }
            int tot_ms = (int)((esp_timer_get_time() - t_start) / 1000LL);
            printf("BULK_RX_DONE bytes=%u chunks=%u crc=%u dup=%u ms=%d\n",
                   rx_bytes, expected_seq, crc_err, dup_cnt, tot_ms);
            fflush(stdout);
        }

        lora_idle();
        lora_reg_write(0x1D, saved_mc1);
        lora_reg_write(0x1E, saved_mc2);
        lora_reg_write(0x21, saved_pre);
        lora_set_tx_power(saved_pwr);
        tdma_set_rf_suspend(false);
        esp_log_level_set("*", ESP_LOG_INFO);
    } else if (strcmp(line, "mhop") == 0) {
        if (!lora_is_initialized() || args == NULL) {
            printf("Usage: mhop tx <bytes> <next> [pwr=10] | mhop relay <bytes> <prev> <next> [pwr=10] | mhop rx <bytes> <prev> [pwr=10]\r\n");
            return;
        }
        char mode[10] = {0};
        unsigned total_bytes = 0, a1 = 0, a2 = 0;
        int pwr = 10;
        int np = sscanf(args, "%9s %u %u %u %d", mode, &total_bytes, &a1, &a2, &pwr);
        int is_tx    = (strcmp(mode, "tx") == 0 && np >= 3);
        int is_relay = (strcmp(mode, "relay") == 0 && np >= 4);
        int is_rx    = (strcmp(mode, "rx") == 0 && np >= 3);
        if (!is_tx && !is_relay && !is_rx) {
            printf("Usage: mhop tx <bytes> <next> [pwr=10] | mhop relay <bytes> <prev> <next> [pwr=10] | mhop rx <bytes> <prev> [pwr=10]\r\n");
            return;
        }
        if (is_tx) {
            if (np >= 4) pwr = (int)a2;
        } else if (is_rx) {
            if (np >= 4) pwr = (int)a2;
        }
        if (pwr < 2) pwr = 2;
        if (pwr > 17) pwr = 17;

        mesh_status_t ms = {0};
        mesh_get_status(&ms);
        uint8_t my_id = ms.node_id;

        const int CHUNK_MAX = 190;
        unsigned total_chunks = (total_bytes + CHUNK_MAX - 1U) / CHUNK_MAX;
        /* Save current SX127x RF state including frequency registers 0x06..0x08 */
        uint8_t saved_f0  = (uint8_t)lora_reg_read(0x06);
        uint8_t saved_f1  = (uint8_t)lora_reg_read(0x07);
        uint8_t saved_f2  = (uint8_t)lora_reg_read(0x08);
        uint8_t saved_mc1 = (uint8_t)lora_reg_read(0x1D);
        uint8_t saved_mc2 = (uint8_t)lora_reg_read(0x1E);
        uint8_t saved_pre = (uint8_t)lora_reg_read(0x21);
        int saved_pwr = lora_get_tx_power();

        /* Dedicated multi-hop frequency: 433.800 MHz (avoids 433.0 / 433.125 MHz mesh) */
        const uint32_t frf = (uint32_t)((433800000ULL << 19) / 32000000ULL);
        esp_log_level_set("*", ESP_LOG_NONE);
        tdma_set_rf_suspend(true);
        lora_sleep();
        lora_reg_write(0x06, (uint8_t)((frf >> 16) & 0xFFU));
        lora_reg_write(0x07, (uint8_t)((frf >> 8) & 0xFFU));
        lora_reg_write(0x08, (uint8_t)(frf & 0xFFU));
        lora_idle();
        lora_reg_write(0x1D, 0x92U); /* BW500, CR4/5 */
        lora_reg_write(0x1E, 0x74U); /* SF7, CRC ON */
        lora_reg_write(0x21, 0x06U); /* Preamble 6 */
        lora_set_tx_power(pwr);

        if (is_tx) {
            uint8_t next_id = (uint8_t)a1;
            printf("MHOP_TX_READY id=%u next=%u chunks=%u bytes=%u pwr=%d freq=433.800\n",
                   my_id, next_id, total_chunks, total_bytes, pwr);
            fflush(stdout);
            int64_t t_start = esp_timer_get_time();
            unsigned ok_cnt = 0, fail_cnt = 0, total_retries = 0;
            uint8_t pkt[200];
            uint8_t ack[16];
            for (unsigned seq = 0; seq < total_chunks; seq++) {
                unsigned rem = total_bytes - seq * CHUNK_MAX;
                int clen = (rem > (unsigned)CHUNK_MAX) ? CHUNK_MAX : (int)rem;
                int need_hex = clen * 2;
                static char rxhex[400];
                int hpos = 0;
                int64_t u_deadline = esp_timer_get_time() + 10000000LL;
                while (hpos < need_hex && esp_timer_get_time() < u_deadline) {
                    uint8_t b = 0;
                    int r = uart_read_bytes(CLI_UART_PORT, &b, 1, pdMS_TO_TICKS(50));
                    if (r <= 0) continue;
                    if ((b >= '0' && b <= '9') || (b >= 'a' && b <= 'f') || (b >= 'A' && b <= 'F')) {
                        rxhex[hpos++] = (char)b;
                    }
                }
                if (hpos != need_hex) {
                    printf("MHOP_TX_ERR uart_hex_timeout seq=%u got=%d/%d\n", seq, hpos, need_hex);
                    fflush(stdout);
                    fail_cnt++;
                    break;
                }
                for (int i = 0; i < clen; i++) {
                    char c1 = rxhex[i * 2], c2 = rxhex[i * 2 + 1];
                    uint8_t v1 = (uint8_t)((c1 <= '9') ? (c1 - '0') : ((c1 | 0x20) - 'a' + 10));
                    uint8_t v2 = (uint8_t)((c2 <= '9') ? (c2 - '0') : ((c2 | 0x20) - 'a' + 10));
                    pkt[6 + i] = (uint8_t)((v1 << 4) | v2);
                }
                pkt[0] = 0xB7U;
                pkt[1] = (uint8_t)(seq & 0xFFU);
                pkt[2] = (uint8_t)((seq >> 8) & 0xFFU);
                pkt[3] = (uint8_t)clen;
                pkt[4] = my_id;
                pkt[5] = next_id;

                int64_t t0 = esp_timer_get_time();
                int ack_ok = 0, tries = 0, ack_rssi = 0, ack_snr_q10 = 0;
                for (tries = 0; tries < 12; tries++) {
                    lora_send_packet(pkt, 6 + clen);
                    lora_start_rx_continuous();
                    int64_t wait_end = esp_timer_get_time() + 1400000LL;
                    while (esp_timer_get_time() < wait_end) {
                        int rl = lora_receive_packet(ack, sizeof(ack));
                        if (rl == 5 && ack[0] == 0xADU &&
                            ack[1] == pkt[1] && ack[2] == pkt[2] &&
                            ack[3] == next_id && ack[4] == my_id) {
                            ack_rssi = lora_packet_rssi();
                            ack_snr_q10 = (int)(lora_packet_snr() * 10.0f);
                            ack_ok = 1;
                            break;
                        }
                        vTaskDelay(1);
                    }
                    if (ack_ok) break;
                    total_retries++;
                }
                int dt_ms = (int)((esp_timer_get_time() - t0) / 1000LL);
                if (ack_ok) ok_cnt++;
                else fail_cnt++;
                printf("MX %u %d %d %d %d %d\n", seq, clen, tries, ack_rssi, ack_snr_q10, dt_ms);
                fflush(stdout);
                if (!ack_ok) break;
            }
            int tot_ms = (int)((esp_timer_get_time() - t_start) / 1000LL);
            printf("MHOP_TX_DONE ok=%u fail=%u retries=%u ms=%d\n", ok_cnt, fail_cnt, total_retries, tot_ms);
            fflush(stdout);
        } else if (is_relay) {
            uint8_t prev_id = (uint8_t)a1;
            uint8_t next_id = (uint8_t)a2;
            printf("MHOP_RELAY_READY id=%u prev=%u next=%u chunks=%u bytes=%u pwr=%d freq=433.800\n",
                   my_id, prev_id, next_id, total_chunks, total_bytes, pwr);
            fflush(stdout);
            lora_start_rx_continuous();
            uint8_t pkt[255];
            uint8_t ack_up[5] = {0xADU, 0, 0, my_id, prev_id};
            uint8_t ack_dn[16];
            unsigned fwd_cnt = 0, dup_cnt = 0, crc_err = 0, fwd_retries = 0;
            int last_seq_ok = -1;
            int64_t last_rx = esp_timer_get_time();
            int64_t t_start = last_rx;
            while (fwd_cnt < total_chunks) {
                if ((esp_timer_get_time() - last_rx) > 35000000LL) break;
                int rl = lora_receive_packet(pkt, sizeof(pkt));
                if (rl < 0) { crc_err++; last_rx = esp_timer_get_time(); continue; }
                if (rl == 0) { vTaskDelay(1); continue; }
                if (rl < 6 || pkt[0] != 0xB7U) continue;
                if (pkt[4] != prev_id || pkt[5] != my_id) continue;
                unsigned seq = (unsigned)pkt[1] | ((unsigned)pkt[2] << 8);
                int clen = pkt[3];
                if (rl != 6 + clen || clen <= 0 || clen > CHUNK_MAX) continue;
                last_rx = esp_timer_get_time();

                if ((int)seq == last_seq_ok) {
                    /* Already forwarded downstream; just re-ACK upstream */
                    dup_cnt++;
                    ack_up[1] = pkt[1]; ack_up[2] = pkt[2];
                    esp_rom_delay_us(2000);
                    lora_send_packet(ack_up, 5);
                    lora_start_rx_continuous();
                    continue;
                }

                /* Forward downstream to next_id and wait for downstream ACK */
                pkt[4] = my_id;
                pkt[5] = next_id;
                int dn_ok = 0;
                for (int tries = 0; tries < 2; tries++) {
                    esp_rom_delay_us(2000);
                    lora_send_packet(pkt, 6 + clen);
                    lora_start_rx_continuous();
                    int64_t wait_end = esp_timer_get_time() + 260000LL;
                    while (esp_timer_get_time() < wait_end) {
                        int al = lora_receive_packet(ack_dn, sizeof(ack_dn));
                        if (al == 5 && ack_dn[0] == 0xADU &&
                            ack_dn[1] == pkt[1] && ack_dn[2] == pkt[2] &&
                            ack_dn[3] == next_id && ack_dn[4] == my_id) {
                            dn_ok = 1;
                            break;
                        }
                        vTaskDelay(1);
                    }
                    if (dn_ok) break;
                    fwd_retries++;
                }
                if (dn_ok) {
                    last_seq_ok = (int)seq;
                    fwd_cnt++;
                    ack_up[1] = pkt[1]; ack_up[2] = pkt[2];
                    esp_rom_delay_us(2000);
                    lora_send_packet(ack_up, 5);
                }
                lora_start_rx_continuous();
            }
            int tot_ms = (int)((esp_timer_get_time() - t_start) / 1000LL);
            printf("MHOP_RELAY_DONE id=%u fwd=%u dup=%u crc=%u retries=%u ms=%d\n",
                   my_id, fwd_cnt, dup_cnt, crc_err, fwd_retries, tot_ms);
            fflush(stdout);
        } else {
            uint8_t prev_id = (uint8_t)a1;
            printf("MHOP_RX_READY id=%u prev=%u chunks=%u bytes=%u pwr=%d freq=433.800\n",
                   my_id, prev_id, total_chunks, total_bytes, pwr);
            fflush(stdout);
            lora_start_rx_continuous();
            uint8_t pkt[255];
            uint8_t ack[5] = {0xADU, 0, 0, my_id, prev_id};
            unsigned expected_seq = 0, rx_bytes = 0, crc_err = 0, dup_cnt = 0;
            int64_t last_rx = esp_timer_get_time();
            int64_t t_start = last_rx;
            static const char hex[] = "0123456789abcdef";
            char hexbuf[390];
            while (expected_seq < total_chunks) {
                if ((esp_timer_get_time() - last_rx) > 35000000LL) break;
                int rl = lora_receive_packet(pkt, sizeof(pkt));
                if (rl < 0) { crc_err++; last_rx = esp_timer_get_time(); continue; }
                if (rl == 0) { vTaskDelay(1); continue; }
                if (rl < 6 || pkt[0] != 0xB7U) continue;
                if (pkt[4] != prev_id || pkt[5] != my_id) continue;
                unsigned seq = (unsigned)pkt[1] | ((unsigned)pkt[2] << 8);
                int clen = pkt[3];
                if (rl != 6 + clen || clen <= 0 || clen > CHUNK_MAX) continue;
                int rssi = lora_packet_rssi();
                int snr_q10 = (int)(lora_packet_snr() * 10.0f);
                last_rx = esp_timer_get_time();
                ack[1] = pkt[1]; ack[2] = pkt[2];
                esp_rom_delay_us(2000);
                lora_send_packet(ack, 5);
                lora_start_rx_continuous();
                if (seq == expected_seq) {
                    uint8_t ucrc = 0;
                    for (int i = 0; i < clen; i++) {
                        uint8_t b = pkt[6 + i];
                        ucrc ^= b;
                        for (int k = 0; k < 8; k++) {
                            ucrc = (ucrc & 0x80U) ? (uint8_t)((ucrc << 1) ^ 0x07U) : (uint8_t)(ucrc << 1);
                        }
                        hexbuf[i * 2]     = hex[(b >> 4) & 0x0F];
                        hexbuf[i * 2 + 1] = hex[b & 0x0F];
                    }
                    hexbuf[clen * 2] = '\0';
                    for (int u_try = 0; u_try < 20; u_try++) {
                        uart_flush_input(CLI_UART_PORT);
                        printf("B%04x:%02x:%02x:%d:%d:%s\n", seq, clen, ucrc, rssi, snr_q10, hexbuf);
                        fflush(stdout);
                        uint8_t uack = 0;
                        int ur = uart_read_bytes(CLI_UART_PORT, &uack, 1, pdMS_TO_TICKS(250));
                        if (ur == 1 && uack == 'K') break;
                    }
                    rx_bytes += (unsigned)clen;
                    expected_seq++;
                } else if (seq < expected_seq) {
                    dup_cnt++;
                }
            }
            int tot_ms = (int)((esp_timer_get_time() - t_start) / 1000LL);
            printf("MHOP_RX_DONE bytes=%u chunks=%u crc=%u dup=%u ms=%d\n",
                   rx_bytes, expected_seq, crc_err, dup_cnt, tot_ms);
            fflush(stdout);
        }

        lora_sleep();
        lora_reg_write(0x06, saved_f0);
        lora_reg_write(0x07, saved_f1);
        lora_reg_write(0x08, saved_f2);
        lora_idle();
        lora_reg_write(0x1D, saved_mc1);
        lora_reg_write(0x1E, saved_mc2);
        lora_reg_write(0x21, saved_pre);
        lora_set_tx_power(saved_pwr);
        tdma_set_rf_suspend(false);
        esp_log_level_set("*", ESP_LOG_INFO);
    } else if (strcmp(line, "xfer") == 0) {
        lora_xfer_handle_cli(args);
    } else if (strcmp(line, "reboot") == 0) {
        printf("Rebooting node...\r\n");
        vTaskDelay(pdMS_TO_TICKS(100));
        esp_restart();
    } else if (os_shell_dispatch(line, args)) {
        return;
    } else {
        printf("Unknown command: '%s'. Type 'help' for list.\r\n", line);
    }
}

void cli_task(void *pvParameters) {
    (void)pvParameters;

    if (!uart_is_driver_installed(CLI_UART_PORT)) {
        uart_driver_install(CLI_UART_PORT, 512, 0, 0, NULL, 0);
    }

    char line[CLI_LINE_MAX];
    size_t pos = 0;

    vTaskDelay(pdMS_TO_TICKS(300));
    xTaskCreate(rcmd_exec_task, "rcmd", 16384, NULL, 4, NULL);
    printf("\r\n[CLI] Interactive UART terminal ready. Type 'help' or 'log 2' to reduce log noise.\r\n");
    printf("lora> ");
    fflush(stdout);

    uint8_t ch = 0;
    for (;;) {
        int r = uart_read_bytes(CLI_UART_PORT, &ch, 1, pdMS_TO_TICKS(50));
        if (r <= 0) {
            continue;
        }

        if (ch == '\r' || ch == '\n') {
            printf("\r\n");
            line[pos] = '\0';
            if (pos > 0) {
                cli_execute_line(line);
                pos = 0;
            }
            printf("lora> ");
            fflush(stdout);
        } else if (ch == '\b' || ch == 0x7F) {
            if (pos > 0) {
                pos--;
                printf("\b \b");
                fflush(stdout);
            }
        } else if (ch >= 0x20 && ch < 0x7F) {
            if (pos < (sizeof(line) - 1)) {
                line[pos++] = (char)ch;
                putchar((int)ch);
                fflush(stdout);
            }
        }
    }
}
