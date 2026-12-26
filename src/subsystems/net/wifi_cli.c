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

/*
 * LoRaAutonomy — Lightweight Wi-Fi STA + Remote TCP CLI Console (port 2323)
 */
#include "subsystems/net/wifi_cli.h"
#include "config.h"

#if __has_include("wifi_secrets.h")
#include "wifi_secrets.h"
#endif

#ifndef WIFI_CLI_SSID
#define WIFI_CLI_SSID ""
#endif
#ifndef WIFI_CLI_PASS
#define WIFI_CLI_PASS ""
#endif
#ifndef WIFI_CLI_PORT
#define WIFI_CLI_PORT 2323
#endif
#ifndef WIFI_OTA_PORT
#define WIFI_OTA_PORT 2324
#endif

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *TAG = "wifi_cli";

/* Implemented in cli.c */
extern void cli_execute_line(char *line);

static volatile bool s_wifi_inited = false;
static volatile bool s_wifi_up     = false;
static volatile bool s_srv_running = false;
static volatile bool s_ota_running = false;
static char          s_ip_str[20]  = "0.0.0.0";
static volatile int  s_listen_fd   = -1;

static void wifi_event_handler(void *arg, esp_event_base_t base,
                               int32_t id, void *data) {
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_wifi_up = false;
        snprintf(s_ip_str, sizeof(s_ip_str), "0.0.0.0");
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        snprintf(s_ip_str, sizeof(s_ip_str), IPSTR, IP2STR(&ev->ip_info.ip));
        s_wifi_up = true;
        ESP_LOGI(TAG, "Wi-Fi connected! IP=%s TCP CLI=:%d", s_ip_str, WIFI_CLI_PORT);
    }
}

static void wifi_tcp_server_task(void *pv) {
    (void)pv;
    s_srv_running = true;

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(WIFI_CLI_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    int lfd = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (lfd < 0) {
        ESP_LOGE(TAG, "socket() failed");
        s_srv_running = false;
        vTaskDelete(NULL);
        return;
    }
    int yes = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    if (bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(lfd, 4) != 0) {
        ESP_LOGE(TAG, "bind/listen failed on :%d", WIFI_CLI_PORT);
        close(lfd);
        s_srv_running = false;
        vTaskDelete(NULL);
        return;
    }
    s_listen_fd = lfd;
    ESP_LOGI(TAG, "Remote CLI listening on TCP port %d", WIFI_CLI_PORT);

    while (s_wifi_inited) {
        struct sockaddr_in cli_addr;
        socklen_t clen = sizeof(cli_addr);
        int cfd = accept(lfd, (struct sockaddr *)&cli_addr, &clen);
        if (cfd < 0) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        struct timeval tv = { .tv_sec = 20, .tv_usec = 0 };
        setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        int ka = 1;
        setsockopt(cfd, SOL_SOCKET, SO_KEEPALIVE, &ka, sizeof(ka));
        const char *banner = "\r\n[LoRaAutonomy Remote CLI] Connected. Output mirrored on UART; type 'quit' to close.\r\nlora> ";
        send(cfd, banner, strlen(banner), 0);

        char line[CLI_LINE_MAX];
        size_t pos = 0;
        char ch = 0;
        while (recv(cfd, &ch, 1, 0) == 1) {
            if (ch == '\r' || ch == '\n') {
                if (pos == 0) continue;
                line[pos] = '\0';
                pos = 0;
                if (strcmp(line, "quit") == 0 || strcmp(line, "exit") == 0) {
                    const char *bye = "Bye.\r\n";
                    send(cfd, bye, strlen(bye), 0);
                    break;
                }
                /* Execute same CLI dispatcher; acknowledge over TCP */
                cli_execute_line(line);
                const char *ok = "OK\r\nlora> ";
                send(cfd, ok, strlen(ok), 0);
            } else if (ch >= 0x20 && ch < 0x7F && pos < sizeof(line) - 1) {
                line[pos++] = ch;
            }
        }
        close(cfd);
    }
    close(lfd);
    s_listen_fd = -1;
    s_srv_running = false;
    vTaskDelete(NULL);
}

/* Lightweight HTTP POST /ota streaming receiver on TCP :2324
 * Usage: curl --data-binary @firmware.bin http://<ip>:2324/ota
 */
static void wifi_ota_server_task(void *pv) {
    (void)pv;
    s_ota_running = true;

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(WIFI_OTA_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    int lfd = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (lfd < 0) {
        ESP_LOGE(TAG, "OTA socket() failed");
        s_ota_running = false;
        vTaskDelete(NULL);
        return;
    }
    int yes = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    if (bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(lfd, 1) != 0) {
        ESP_LOGE(TAG, "OTA bind/listen failed on :%d", WIFI_OTA_PORT);
        close(lfd);
        s_ota_running = false;
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "Wi-Fi HTTP OTA listening on port %d (POST /ota)", WIFI_OTA_PORT);

    static uint8_t buf[1024];
    while (s_wifi_inited) {
        struct sockaddr_in cli_addr;
        socklen_t clen = sizeof(cli_addr);
        int cfd = accept(lfd, (struct sockaddr *)&cli_addr, &clen);
        if (cfd < 0) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        struct timeval tv = { .tv_sec = 15, .tv_usec = 0 };
        setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

        /* Read HTTP headers */
        char hdr[1024];
        int hlen = 0;
        char *body_start = NULL;
        while (hlen < (int)sizeof(hdr) - 1) {
            int r = recv(cfd, hdr + hlen, sizeof(hdr) - 1 - hlen, 0);
            if (r <= 0) break;
            hlen += r;
            hdr[hlen] = '\0';
            body_start = strstr(hdr, "\r\n\r\n");
            if (body_start) {
                body_start += 4;
                break;
            }
        }
        if (!body_start || strncmp(hdr, "POST /ota", 9) != 0) {
            const char *resp = "HTTP/1.1 400 Bad Request\r\nConnection: close\r\n\r\nUse POST /ota with --data-binary\n";
            send(cfd, resp, strlen(resp), 0);
            close(cfd);
            continue;
        }

        long content_len = -1;
        char *cl = strstr(hdr, "Content-Length:");
        if (!cl) cl = strstr(hdr, "content-length:");
        if (cl) content_len = strtol(cl + 15, NULL, 10);

        const esp_partition_t *update_part = esp_ota_get_next_update_partition(NULL);
        if (!update_part || content_len <= 0 || (uint64_t)content_len > (uint64_t)update_part->size) {
            const char *resp = "HTTP/1.1 500 OTA Partition Error\r\nConnection: close\r\n\r\nNo dual-OTA slot or image too big\n";
            send(cfd, resp, strlen(resp), 0);
            close(cfd);
            continue;
        }

        ESP_LOGI(TAG, "Wi-Fi OTA starting: %ld bytes -> %s @ 0x%06lx",
                 content_len, update_part->label, (unsigned long)update_part->address);

        esp_ota_handle_t ota_handle = 0;
        esp_err_t err = esp_ota_begin(update_part, (size_t)content_len, &ota_handle);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "esp_ota_begin failed: %s", esp_err_to_name(err));
            const char *resp = "HTTP/1.1 500 OTA Begin Failed\r\nConnection: close\r\n\r\nesp_ota_begin failed\n";
            send(cfd, resp, strlen(resp), 0);
            close(cfd);
            continue;
        }

        long written = 0;
        int initial_body = hlen - (int)(body_start - hdr);
        if (initial_body > 0) {
            err = esp_ota_write(ota_handle, body_start, (size_t)initial_body);
            written += initial_body;
        } else if (strstr(hdr, "100-continue") || strstr(hdr, "100-Continue")) {
            const char *cont = "HTTP/1.1 100 Continue\r\n\r\n";
            send(cfd, cont, strlen(cont), 0);
        }
        while (err == ESP_OK && written < content_len) {
            size_t want = (size_t)(content_len - written);
            if (want > sizeof(buf)) want = sizeof(buf);
            int r = recv(cfd, buf, want, 0);
            if (r <= 0) {
                err = ESP_FAIL;
                break;
            }
            err = esp_ota_write(ota_handle, buf, (size_t)r);
            written += r;
        }

        if (err == ESP_OK && written == content_len) {
            err = esp_ota_end(ota_handle);
            if (err == ESP_OK) {
                err = esp_ota_set_boot_partition(update_part);
            }
        } else {
            esp_ota_abort(ota_handle);
        }

        if (err == ESP_OK) {
            char ok[160];
            snprintf(ok, sizeof(ok),
                     "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\nOTA OK: %ld bytes -> %s. Rebooting!\n",
                     written, update_part->label);
            send(cfd, ok, strlen(ok), 0);
            close(cfd);
            ESP_LOGI(TAG, "Wi-Fi OTA SUCCESS (%ld bytes -> %s). Rebooting in 500 ms...",
                     written, update_part->label);
            vTaskDelay(pdMS_TO_TICKS(500));
            esp_restart();
        } else {
            ESP_LOGE(TAG, "Wi-Fi OTA FAILED (%ld/%ld bytes): %s",
                     written, content_len, esp_err_to_name(err));
            const char *resp = "HTTP/1.1 500 OTA Failed\r\nConnection: close\r\n\r\nOTA write/verify failed\n";
            send(cfd, resp, strlen(resp), 0);
            close(cfd);
        }
    }
    close(lfd);
    s_ota_running = false;
    vTaskDelete(NULL);
}

static void wifi_cli_start(void) {
    if (strlen(WIFI_CLI_SSID) == 0) {
        printf("Wi-Fi SSID not configured (create include/wifi_secrets.h).\r\n");
        return;
    }
    if (!s_wifi_inited) {
        esp_err_t nvs = nvs_flash_init();
        if (nvs == ESP_ERR_NVS_NO_FREE_PAGES || nvs == ESP_ERR_NVS_NEW_VERSION_FOUND) {
            nvs_flash_erase();
            nvs_flash_init();
        }
        esp_netif_init();
        esp_err_t ev = esp_event_loop_create_default();
        (void)ev;
        esp_netif_create_default_wifi_sta();

        wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        esp_wifi_init(&cfg);
        esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL);
        esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL);

        wifi_config_t wcfg = {0};
        strncpy((char *)wcfg.sta.ssid, WIFI_CLI_SSID, sizeof(wcfg.sta.ssid) - 1);
        strncpy((char *)wcfg.sta.password, WIFI_CLI_PASS, sizeof(wcfg.sta.password) - 1);
        wcfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

        esp_wifi_set_mode(WIFI_MODE_STA);
        esp_wifi_set_config(WIFI_IF_STA, &wcfg);
        esp_wifi_start();
        /* Disable modem sleep to prevent idle disconnects on APs during long sessions */
        esp_wifi_set_ps(WIFI_PS_NONE);
        /* Cap TX power (~13 dBm) to prevent 3.3V brownout on boards sharing LDO with SX1278 */
        esp_wifi_set_max_tx_power(52);
        s_wifi_inited = true;
    }
    if (!s_srv_running) {
        xTaskCreate(wifi_tcp_server_task, "wifi_cli", 24576, NULL, 3, NULL);
    }
    if (!s_ota_running) {
        xTaskCreate(wifi_ota_server_task, "wifi_ota", 6144, NULL, 3, NULL);
    }
    printf("Wi-Fi STA connecting to '%s' (CLI :%d, OTA :%d)...\r\n",
           WIFI_CLI_SSID, WIFI_CLI_PORT, WIFI_OTA_PORT);
}

bool wifi_cli_is_up(void) {
    return s_wifi_up;
}

const char *wifi_cli_get_ip(void) {
    return s_ip_str;
}

void wifi_cli_autostart(void) {
    if (strlen(WIFI_CLI_SSID) == 0) {
        ESP_LOGW(TAG, "WIFI_AUTOSTART enabled, but WIFI_CLI_SSID is empty");
        return;
    }
    ESP_LOGI(TAG, "Auto-starting Wi-Fi STA ('%s', TCP CLI :%d)...", WIFI_CLI_SSID, WIFI_CLI_PORT);
    wifi_cli_start();
}

void wifi_cli_handle_cli(char *args) {
    if (!args || strcmp(args, "status") == 0) {
        printf("Wi-Fi CLI: init=%s connected=%s ssid='%s' ip=%s port=%d ota_port=%d\r\n",
               s_wifi_inited ? "YES" : "NO",
               s_wifi_up ? "YES" : "NO",
               WIFI_CLI_SSID, s_ip_str, WIFI_CLI_PORT, WIFI_OTA_PORT);
        printf("Usage: wifi <on|off|status>\r\n");
    } else if (strcmp(args, "on") == 0) {
        wifi_cli_start();
    } else if (strcmp(args, "off") == 0) {
        if (s_wifi_inited) {
            esp_wifi_disconnect();
            esp_wifi_stop();
            s_wifi_up = false;
            snprintf(s_ip_str, sizeof(s_ip_str), "0.0.0.0");
            printf("Wi-Fi stopped.\r\n");
        }
    } else {
        printf("Usage: wifi <on|off|status>\r\n");
    }
}
