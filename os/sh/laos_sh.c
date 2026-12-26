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

#include "laos_sh.h"
#include "laos_vm.h"
#include "dingrid/dg_crypto.h"
#include "dingrid/dg_compress.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *ring_name(laos_ring_t r) {
    return (r == LAOS_RING_0_KERNEL) ? "root" :
           (r == LAOS_RING_1_SERVICE) ? "svc" : "user";
}

void laos_sh_init(laos_sys_t *sys, const laos_hal_t *hal) {
    laos_boot_init(&sys->boot, 1);
    laos_boot_select_slot(&sys->boot);
    laos_boot_confirm(&sys->boot);
    laos_kernel_init(&sys->kernel, hal);
    laos_vfs_init(&sys->vfs);
    sys->running = 1;
    laos_klog(&sys->kernel, "vfs", "mounted rootfs (/proc /etc /dev /bin /tmp /home /var)");
    laos_klog(&sys->kernel, "boot", "slot_0 confirmed VALID (v1)");
}

void laos_sh_prompt(const laos_sys_t *sys) {
    printf("%s@laos[r%d]:/# ", ring_name(sys->kernel.cur_ring), (int)sys->kernel.cur_ring);
    fflush(stdout);
}

static void print_ls(const laos_vfs_t *vfs, const char *path, int long_fmt) {
    for (size_t i = 0; i < LAOS_MAX_INODES; i++) {
        const laos_inode_t *in = &vfs->inodes[i];
        if (in->type == LAOS_INO_FREE) continue;
        if (path && path[0] && strcmp(path, "/") != 0) {
            size_t plen = strlen(path);
            if (strncmp(in->path, path, plen) != 0) continue;
        }
        if (long_fmt) {
            char tc = (in->type == LAOS_INO_DIR) ? 'd' : (in->type == LAOS_INO_DEV ? 'c' : '-');
            printf("%c%03o  uid=%-4u %5u B  %s\n",
                   tc, (unsigned)in->mode, (unsigned)in->uid, (unsigned)in->size, in->path);
        } else {
            printf("%s\n", in->path);
        }
    }
}

void laos_sh_exec(laos_sys_t *sys, char *line) {
    while (*line == ' ' || *line == '\t') line++;
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n' || line[len - 1] == ' ')) {
        line[--len] = '\0';
    }
    if (len == 0) return;

    char *sp = strchr(line, ' ');
    char *args = NULL;
    if (sp) {
        *sp = '\0';
        args = sp + 1;
        while (*args == ' ') args++;
    }

    laos_kernel_t *k = &sys->kernel;
    if (strcmp(line, "help") == 0) {
        printf("LAOS v1.0 Shell Commands:\n");
        printf("  uname [-a] | uptime | id | whoami | su <0|1|3> | ps | kill <pid> | dmesg\n");
        printf("  ls [-l] [path] | mkdir <p> | touch <p> | write <p> <txt> | cat <p> | rm <p> | chmod <oct> <p>\n");
        printf("  boot | crypto | vm <asm; ...> | echo <txt> | clear | exit\n");
    } else if (strcmp(line, "uname") == 0) {
        if (args && strstr(args, "-a")) {
            printf("LAOS laos-node 1.0.0 portable-c99 zero-heap DinGrid-v2\n");
        } else {
            printf("LAOS\n");
        }
    } else if (strcmp(line, "uptime") == 0) {
        printf("up %llu ms\n", (unsigned long long)laos_uptime_ms(k));
    } else if (strcmp(line, "id") == 0) {
        printf("uid=%u(%s) gid=%u ring=%d\n",
               (unsigned)k->cur_uid, ring_name(k->cur_ring),
               (unsigned)k->cur_gid, (int)k->cur_ring);
    } else if (strcmp(line, "whoami") == 0) {
        printf("%s\n", ring_name(k->cur_ring));
    } else if (strcmp(line, "su") == 0) {
        int r = args ? atoi(args) : 0;
        if (laos_su(k, (laos_ring_t)r) == 0) {
            printf("Switched to Ring %d (%s)\n", r, ring_name(k->cur_ring));
        } else {
            printf("Usage: su <0|1|3>\n");
        }
    } else if (strcmp(line, "ps") == 0) {
        printf("  PID  PPID   UID  RING  PRIO  NAME\n");
        for (size_t i = 0; i < LAOS_MAX_PROCS; i++) {
            const laos_proc_t *p = &k->procs[i];
            if (p->state == LAOS_PS_UNUSED) continue;
            printf("%5u %5u %5u %5d %5u  %s\n",
                   (unsigned)p->pid, (unsigned)p->ppid, (unsigned)p->uid,
                   (int)p->ring, (unsigned)p->prio, p->name);
        }
    } else if (strcmp(line, "kill") == 0 && args) {
        int rc = laos_proc_kill(k, (uint16_t)atoi(args));
        if (rc == 0) printf("killed %s\n", args);
        else printf("kill: failed (%d: %s)\n", rc, rc == -2 ? "protected init" : (rc == -3 ? "EACCES" : "ESRCH"));
    } else if (strcmp(line, "dmesg") == 0) {
        uint8_t start = (k->dmesg_count < LAOS_DMESG_LINES) ? 0 : k->dmesg_head;
        for (uint8_t i = 0; i < k->dmesg_count; i++) {
            uint8_t idx = (uint8_t)((start + i) % LAOS_DMESG_LINES);
            printf("%s\n", k->dmesg[idx]);
        }
    } else if (strcmp(line, "ls") == 0) {
        int long_fmt = 0;
        const char *path = "/";
        if (args && strncmp(args, "-l", 2) == 0) {
            long_fmt = 1;
            path = (args[2] == ' ') ? (args + 3) : "/";
        } else if (args && args[0]) {
            path = args;
        }
        print_ls(&sys->vfs, path, long_fmt);
    } else if (strcmp(line, "mkdir") == 0 && args) {
        int rc = laos_vfs_mkdir(&sys->vfs, k->cur_uid, args, 0755);
        if (rc != 0) printf("mkdir: failed (%d)\n", rc);
    } else if (strcmp(line, "touch") == 0 && args) {
        int rc = laos_vfs_touch(&sys->vfs, k->cur_uid, args, 0644);
        if (rc != 0) printf("touch: failed (%d)\n", rc);
    } else if (strcmp(line, "write") == 0 && args) {
        char *sp2 = strchr(args, ' ');
        if (!sp2) { printf("Usage: write <path> <text>\n"); return; }
        *sp2 = '\0';
        const char *txt = sp2 + 1;
        int rc = laos_vfs_write(&sys->vfs, k->cur_uid, args, (const uint8_t *)txt, strlen(txt));
        if (rc < 0) printf("write: failed (%d: %s)\n", rc, rc == -3 ? "EACCES" : "ERR");
        else printf("wrote %d B -> %s\n", rc, args);
    } else if (strcmp(line, "cat") == 0 && args) {
        uint8_t buf[LAOS_FILE_MAX + 1];
        int n = laos_vfs_read(&sys->vfs, k->cur_uid, args, buf, LAOS_FILE_MAX);
        if (n < 0) printf("cat: %s: %s\n", args, n == -3 ? "Permission denied (EACCES)" : "No such file");
        else { buf[n] = '\0'; printf("%s%s", (char *)buf, (n > 0 && buf[n - 1] == '\n') ? "" : "\n"); }
    } else if (strcmp(line, "rm") == 0 && args) {
        int rc = laos_vfs_rm(&sys->vfs, k->cur_uid, args);
        if (rc != 0) printf("rm: failed (%d)\n", rc);
    } else if (strcmp(line, "chmod") == 0 && args) {
        unsigned mode = 0; char path[LAOS_PATH_LEN] = {0};
        if (sscanf(args, "%o %47s", &mode, path) == 2) {
            int rc = laos_vfs_chmod(&sys->vfs, k->cur_uid, path, (uint16_t)mode);
            if (rc != 0) printf("chmod: failed (%d)\n", rc);
        } else printf("Usage: chmod <octal> <path>\n");
    } else if (strcmp(line, "boot") == 0) {
        printf("active_slot=%u min_allowed_version=%lu\n",
               (unsigned)sys->boot.active_slot, (unsigned long)sys->boot.min_allowed_version);
        for (int i = 0; i < (int)LAOS_SLOT_COUNT; i++) {
            printf("  slot_%d: state=%u ver=%lu size=%lu B attempts=%lu\n",
                   i, (unsigned)sys->boot.slots[i].state,
                   (unsigned long)sys->boot.slots[i].version,
                   (unsigned long)sys->boot.slots[i].size,
                   (unsigned long)sys->boot.slots[i].boot_attempts);
        }
    } else if (strcmp(line, "crypto") == 0) {
        uint8_t key[32]; for (int i = 0; i < 32; i++) key[i] = (uint8_t)i;
        const uint8_t msg[] = "LAOS Ring0 ChaCha20+SipHash24+RLE OK";
        uint8_t sbuf[80], obuf[80], cbuf[96], dbuf[96];
        dg_crypto_ctx_t ctx; dg_crypto_init(&ctx, key);
        size_t sl = dg_crypto_seal(&ctx, 1, 244, msg, strlen((const char *)msg), sbuf, sizeof(sbuf));
        int ol = dg_crypto_open(&ctx, 1, 244, sbuf, sl, obuf, sizeof(obuf));
        size_t cl = dg_compress_encode(msg, strlen((const char *)msg), cbuf, sizeof(cbuf));
        int dl = dg_compress_decode(cbuf, cl, dbuf, sizeof(dbuf));
        printf("CRYPTO: ChaCha20+SipHash24 [%s] | COMPRESS: RLE %u->%u B [%s]\n",
               (ol == (int)strlen((const char *)msg) && memcmp(msg, obuf, (size_t)ol) == 0) ? "PASS" : "FAIL",
               (unsigned)strlen((const char *)msg), (unsigned)cl,
               (dl == (int)strlen((const char *)msg)) ? "PASS" : "FAIL");
    } else if (strcmp(line, "vm") == 0 && args) {
        uint8_t code[128];
        int n = laos_vm_assemble(args, code, sizeof(code));
        if (n < 0) { printf("vm: syntax error\n"); return; }
        printf("vm: assembled %d bytes:", n);
        for (int i = 0; i < n; i++) printf(" %02X", code[i]);
        printf("\n");
        laos_vm_t vm;
        int rc = laos_vm_run(&vm, code, (size_t)n, 10000);
        if (rc != 0) printf("vm: fault (%d)\n", rc);
        else if (vm.out_len > 0) printf("vm: out -> %s", vm.out_buf);
        else printf("vm: halted cleanly (%lu steps)\n", (unsigned long)vm.steps);
    } else if (strcmp(line, "echo") == 0) {
        printf("%s\n", args ? args : "");
    } else if (strcmp(line, "clear") == 0) {
        printf("\033[2J\033[H");
    } else if (strcmp(line, "exit") == 0 || strcmp(line, "quit") == 0) {
        sys->running = 0;
    } else {
        printf("laos-sh: %s: command not found\n", line);
    }
}
