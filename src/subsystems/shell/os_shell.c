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

#include "subsystems/shell/os_shell.h"
#include "subsystems/core/diag.h"
#include "subsystems/hard/hard.h"
#include "subsystems/lora_tdma/mesh.h"
#include "subsystems/lora_tdma/tdma.h"
#include "subsystems/net/wifi_cli.h"
#include "drivers/sx127x.h"
#include "dingrid/dg_crypto.h"
#include "dingrid/dg_compress.h"
#include "laos/vfs.h"
#include "laos/bash.h"
#include "kernel.h"
#include "config.h"

#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static os_ring_t s_ring = OS_RING_0_KERNEL;

#define ENV_MAX 8
typedef struct {
    char key[16];
    char val[32];
} env_kv_t;

static env_kv_t s_env[ENV_MAX] = {
    { "USER",  "root" },
    { "SHELL", "/bin/lora-sh" },
    { "PATH",  "/bin:/sbin:/usr/bin" },
    { "HOME",  "/" },
    { "TERM",  "vt100" },
    { "RING",  "0" },
    { "", "" },
    { "", "" },
};

os_ring_t os_shell_get_ring(void) {
    return s_ring;
}

void os_shell_set_ring(os_ring_t ring) {
    s_ring = ring;
    snprintf(s_env[0].val, sizeof(s_env[0].val), "%s",
             (ring == OS_RING_0_KERNEL) ? "root" :
             (ring == OS_RING_1_SERVICE) ? "svc" : "user");
    snprintf(s_env[5].val, sizeof(s_env[5].val), "%d", (int)ring);
}

static void os_cmd_uname(const char *args) {
    esp_chip_info_t ci;
    esp_chip_info(&ci);
    if (args && strstr(args, "-a")) {
        printf("LoRaAutonomyOS %s v%s %s %d-core rev%d FreeRTOS/ESP-IDF DinGrid-v2\r\n",
               BOARD_NAME, LORA_AUTONOMY_VERSION,
               (ci.model == CHIP_ESP32C6) ? "riscv32" : "xtensa-lx6",
               ci.cores, ci.revision);
    } else {
        printf("LoRaAutonomyOS\r\n");
    }
}

static void os_cmd_uptime(void) {
    uint64_t sec = (uint64_t)(esp_timer_get_time() / 1000000ULL);
    uint64_t d = sec / 86400ULL;
    uint64_t h = (sec % 86400ULL) / 3600ULL;
    uint64_t m = (sec % 3600ULL) / 60ULL;
    uint64_t s = sec % 60ULL;
    mesh_status_t ms = {0};
    mesh_get_status(&ms);
    printf("up %llu d %02llu:%02llu:%02llu | nodes=%u | heap=%lu B\r\n",
           (unsigned long long)d, (unsigned long long)h,
           (unsigned long long)m, (unsigned long long)s,
           ms.cluster_size, (unsigned long)esp_get_free_heap_size());
}

static void os_cmd_free(void) {
    size_t free_b = esp_get_free_heap_size();
    size_t min_b  = esp_get_minimum_free_heap_size();
    size_t max_b  = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    size_t tot_b  = heap_caps_get_total_size(MALLOC_CAP_8BIT);
    size_t used_b = (tot_b > free_b) ? (tot_b - free_b) : 0;
    printf("              total        used        free      min_free   largest\r\n");
    printf("Mem:    %11u %11u %11u %11u %9u\r\n",
           (unsigned)tot_b, (unsigned)used_b, (unsigned)free_b,
           (unsigned)min_b, (unsigned)max_b);
}

static void os_cmd_df(void) {
    printf("Filesystem        Size     Offset   Type\r\n");
    esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, NULL);
    while (it != NULL) {
        const esp_partition_t *p = esp_partition_get(it);
        printf("%-14s %6luK  0x%06lX   %s\r\n",
               p->label, (unsigned long)(p->size / 1024U),
               (unsigned long)p->address,
               (p->type == ESP_PARTITION_TYPE_APP) ? "app" : "data");
        it = esp_partition_next(it);
    }
    esp_partition_iterator_release(it);
}

static void os_cmd_ls(const char *path) {
    if (!path || strlen(path) == 0 || strcmp(path, "/") == 0) {
        printf("drwxr-xr-x  proc/\r\n");
        printf("drwxr-xr-x  etc/\r\n");
        printf("drwxr-xr-x  dev/\r\n");
        printf("drwxr-xr-x  bin/\r\n");
    } else if (strcmp(path, "/proc") == 0 || strcmp(path, "proc") == 0) {
        printf("-r--r--r--  version\r\n");
        printf("-r--r--r--  uptime\r\n");
        printf("-r--r--r--  meminfo\r\n");
        printf("-r--r--r--  mesh\r\n");
        printf("-r--r--r--  radio\r\n");
        printf("-r--r--r--  ring\r\n");
        printf("-r--r--r--  dmesg\r\n");
    } else if (strcmp(path, "/etc") == 0 || strcmp(path, "etc") == 0) {
        printf("-r--r--r--  hostname\r\n");
        printf("-r--r--r--  config\r\n");
    } else if (strcmp(path, "/dev") == 0 || strcmp(path, "dev") == 0) {
        printf("crw-rw----  sx1278\r\n");
        printf("crw-rw----  uart0\r\n");
        printf("crw-rw----  i2c0\r\n");
    } else if (strcmp(path, "/bin") == 0 || strcmp(path, "bin") == 0) {
        printf("xfer  ota  cmd  bulk  mhop  mesh  status  crypto  dmesg  ps  free  df\r\n");
    } else {
        printf("ls: %s: No such file or directory\r\n", path);
    }
}

static void os_cmd_cat(const char *path) {
    if (!path) { printf("Usage: cat /proc/<file>\r\n"); return; }
    if (strcmp(path, "/proc/version") == 0) {
        os_cmd_uname("-a");
    } else if (strcmp(path, "/proc/uptime") == 0) {
        os_cmd_uptime();
    } else if (strcmp(path, "/proc/meminfo") == 0) {
        os_cmd_free();
    } else if (strcmp(path, "/proc/ring") == 0) {
        printf("Ring=%d (%s)\r\n", (int)s_ring,
               (s_ring == OS_RING_0_KERNEL) ? "KERNEL" :
               (s_ring == OS_RING_1_SERVICE) ? "SERVICE" : "USER");
    } else if (strcmp(path, "/proc/radio") == 0) {
        printf("freq=%lu Hz | hop=%s ch=%u hops=%lu | pwr=%d dBm\r\n",
               (unsigned long)lora_get_freq_hz(),
               tdma_is_hopping() ? "ON" : "OFF",
               tdma_get_hop_channel(),
               (unsigned long)tdma_get_hop_count(),
               lora_get_tx_power());
    } else if (strcmp(path, "/proc/mesh") == 0) {
        mesh_status_t ms = {0};
        mesh_get_status(&ms);
        printf("node=%u master=%u slot=%u/%u cluster=%u state=%s\r\n",
               ms.node_id, ms.master_id, ms.my_slot, ms.max_slots,
               ms.cluster_size, mesh_state_str(ms.state));
    } else if (strcmp(path, "/etc/hostname") == 0) {
        mesh_status_t ms = {0};
        mesh_get_status(&ms);
        printf("lora-node-%u\r\n", ms.node_id);
    } else if (strcmp(path, "/etc/config") == 0) {
        printf("board=%s\nversion=%s\nwifi_ip=%s\nhopping=%s\n",
               BOARD_NAME, LORA_AUTONOMY_VERSION, wifi_cli_get_ip(),
               tdma_is_hopping() ? "on" : "off");
    } else if (strcmp(path, "/proc/dmesg") == 0) {
        diag_event_t ev[DIAG_EVENT_MAX];
        int n = diag_get_events(ev, DIAG_EVENT_MAX);
        for (int i = 0; i < n; i++) {
            printf("[%10lu ms] %-8s %s\r\n", (unsigned long)ev[i].uptime_ms, ev[i].tag, ev[i].msg);
        }
    } else {
        printf("cat: %s: No such file\r\n", path);
    }
}

static void os_cmd_crypto_selftest(void) {
    uint8_t key[32];
    for (int i = 0; i < 32; i++) key[i] = (uint8_t)(i + 1);
    const uint8_t msg[] = "LoRaAutonomy Ring0 ChaCha20+SipHash24 OK";
    uint8_t sealed[80], opened[80], comp[96], decomp[96];

    dg_crypto_ctx_t ctx;
    dg_crypto_init(&ctx, key);
    int64_t t0 = esp_timer_get_time();
    size_t slen = dg_crypto_seal(&ctx, 1, 244, msg, strlen((const char *)msg), sealed, sizeof(sealed));
    int olen = dg_crypto_open(&ctx, 1, 244, sealed, slen, opened, sizeof(opened));
    int64_t dt_crypto = esp_timer_get_time() - t0;

    int tamper = 0;
    sealed[3] ^= 1U;
    if (dg_crypto_open(&ctx, 1, 244, sealed, slen, opened, sizeof(opened)) == -1) tamper = 1;

    t0 = esp_timer_get_time();
    size_t clen = dg_compress_encode(msg, strlen((const char *)msg), comp, sizeof(comp));
    int dlen = dg_compress_decode(comp, clen, decomp, sizeof(decomp));
    int64_t dt_comp = esp_timer_get_time() - t0;

    printf("CRYPTO  : ChaCha20+SipHash24 [%s] tamper_block=%s (%lld us)\r\n",
           (olen == (int)strlen((const char *)msg) && memcmp(msg, opened, olen) == 0) ? "PASS" : "FAIL",
           tamper ? "OK" : "FAIL", (long long)dt_crypto);
    printf("COMPRESS: PackBits RLE %u->%u B [%s] (%lld us)\r\n",
           (unsigned)strlen((const char *)msg), (unsigned)clen,
           (dlen == (int)strlen((const char *)msg)) ? "PASS" : "FAIL",
           (long long)dt_comp);
}

static bool s_laos_v2_ready = false;

static void ensure_laos_v2(void) {
    if (!s_laos_v2_ready) {
        vfs_v2_init();
        bash_init();
        s_laos_v2_ready = true;
    }
}

static void os_cmd_bash(const char *args) {
    ensure_laos_v2();
    if (!args || !args[0]) {
        printf("LAOS Bash 2.0 (zero-heap, POSIX-compatible, 26 GNU utils + lcc/lrun)\r\n");
        printf("Usage: bash <script or cmdline>  (e.g. bash for i in 1 2 3; do echo $i; done)\r\n");
        return;
    }
    const char *cmd = args;
    if (strncmp(cmd, "-c ", 3) == 0) cmd += 3;
    g_k.stdout_cap_len = 0;
    g_k.stdout_capture[0] = '\0';
    int rc = bash_exec(cmd);
    if (g_k.stdout_cap_len > 0) {
        for (size_t i = 0; i < g_k.stdout_cap_len; i++) {
            if (g_k.stdout_capture[i] == '\n') putchar('\r');
            putchar(g_k.stdout_capture[i]);
        }
        fflush(stdout);
    }
    if (rc != 0) printf("[exit %d]\r\n", rc);
}

void os_shell_print_help(void) {
    printf("\r\n--- OS Shell (GNU/Linux style + Ring 0/1/3 + LAOS Bash 2.0) ---\r\n");
    printf("  bash <cmd|script> | sh <cmd>  (full Bash: | > >> if/for/while/case $((..)) $(..) lcc/lrun)\r\n");
    printf("  uname [-a] | uptime | free | df | date | clear | echo <msg>\r\n");
    printf("  ls [path]  | cat /proc/<version|uptime|meminfo|mesh|radio|ring|dmesg>\r\n");
    printf("  id | whoami | su <0|1|3> | env | export K=V | dmesg | crypto\r\n");
}

bool os_shell_dispatch(const char *cmd, char *args) {
    if (strcmp(cmd, "bash") == 0 || strcmp(cmd, "sh") == 0) {
        os_cmd_bash(args);
        return true;
    } else if (strcmp(cmd, "uname") == 0) {
        os_cmd_uname(args);
        return true;
    } else if (strcmp(cmd, "uptime") == 0) {
        os_cmd_uptime();
        return true;
    } else if (strcmp(cmd, "free") == 0) {
        os_cmd_free();
        return true;
    } else if (strcmp(cmd, "df") == 0) {
        os_cmd_df();
        return true;
    } else if (strcmp(cmd, "ls") == 0) {
        os_cmd_ls(args);
        return true;
    } else if (strcmp(cmd, "cat") == 0) {
        os_cmd_cat(args);
        return true;
    } else if (strcmp(cmd, "dmesg") == 0) {
        diag_event_t ev[DIAG_EVENT_MAX];
        int n = diag_get_events(ev, DIAG_EVENT_MAX);
        for (int i = 0; i < n; i++) {
            printf("[%10lu ms] %-8s %s\r\n", (unsigned long)ev[i].uptime_ms, ev[i].tag, ev[i].msg);
        }
        return true;
    } else if (strcmp(cmd, "id") == 0) {
        printf("uid=%d(%s) ring=%d(%s)\r\n",
               (int)s_ring, s_env[0].val, (int)s_ring,
               (s_ring == OS_RING_0_KERNEL) ? "KERNEL" :
               (s_ring == OS_RING_1_SERVICE) ? "SERVICE" : "USER");
        return true;
    } else if (strcmp(cmd, "whoami") == 0) {
        printf("%s\r\n", s_env[0].val);
        return true;
    } else if (strcmp(cmd, "su") == 0) {
        if (!args) { printf("Usage: su <0|1|3>\r\n"); return true; }
        int r = atoi(args);
        if (r == 0 || r == 1 || r == 3) {
            os_shell_set_ring((os_ring_t)r);
            printf("Switched to Ring %d (%s)\r\n", r, s_env[0].val);
        } else {
            printf("Invalid ring. Use 0 (KERNEL), 1 (SERVICE), or 3 (USER).\r\n");
        }
        return true;
    } else if (strcmp(cmd, "env") == 0) {
        for (int i = 0; i < ENV_MAX; i++) {
            if (s_env[i].key[0]) printf("%s=%s\r\n", s_env[i].key, s_env[i].val);
        }
        return true;
    } else if (strcmp(cmd, "export") == 0 && args) {
        char *eq = strchr(args, '=');
        if (!eq) { printf("Usage: export KEY=VALUE\r\n"); return true; }
        *eq = '\0';
        const char *val = eq + 1;
        for (int i = 0; i < ENV_MAX; i++) {
            if (s_env[i].key[0] == '\0' || strcmp(s_env[i].key, args) == 0) {
                snprintf(s_env[i].key, sizeof(s_env[i].key), "%s", args);
                snprintf(s_env[i].val, sizeof(s_env[i].val), "%s", val);
                return true;
            }
        }
        printf("export: env table full\r\n");
        return true;
    } else if (strcmp(cmd, "echo") == 0) {
        printf("%s\r\n", args ? args : "");
        return true;
    } else if (strcmp(cmd, "clear") == 0) {
        printf("\033[2J\033[H");
        fflush(stdout);
        return true;
    } else if (strcmp(cmd, "date") == 0) {
        hard_telemetry_t h = {0};
        hard_get_telemetry(&h);
        printf("%04u-%02u-%02u %02u:%02u:%02u UTC (epoch=%llu)\r\n",
               h.rtc_time.year, h.rtc_time.month, h.rtc_time.day,
               h.rtc_time.hours, h.rtc_time.minutes, h.rtc_time.seconds,
               (unsigned long long)h.unix_time_sec);
        return true;
    } else if (strcmp(cmd, "crypto") == 0) {
        os_cmd_crypto_selftest();
        return true;
    } else if (strcmp(cmd, "ps") == 0) {
        kernel_task_info_t list[TASKS_MAX];
        int n = kernel_get_tasks(list, TASKS_MAX);
        printf("PID  NAME           PRIO  STACK_MIN\r\n");
        for (int i = 0; i < n; i++) {
            printf("%3d  %-14s %4u  %9lu\r\n",
                   i, list[i].name, (unsigned)list[i].priority,
                   (unsigned long)list[i].stack_hwm_bytes);
        }
        return true;
    }
    return false;
}
