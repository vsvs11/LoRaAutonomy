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

#include "laos_kernel.h"
#include <stdio.h>
#include <string.h>

void laos_kernel_init(laos_kernel_t *k, const laos_hal_t *hal) {
    memset(k, 0, sizeof(*k));
    if (hal) k->hal = *hal;
    k->next_pid = 1;
    k->cur_ring = LAOS_RING_0_KERNEL;
    k->cur_uid = 0;
    k->cur_gid = 0;
    k->boot_ms = k->hal.tick_ms ? k->hal.tick_ms() : 0ULL;

    laos_proc_spawn(k, 0, "init",      LAOS_RING_0_KERNEL,  10);
    laos_proc_spawn(k, 1, "dftdma-d",  LAOS_RING_1_SERVICE,  9);
    laos_proc_spawn(k, 1, "sec-d",     LAOS_RING_0_KERNEL,   8);
    laos_proc_spawn(k, 1, "ota-d",     LAOS_RING_1_SERVICE,  6);
    laos_proc_spawn(k, 1, "laos-sh",   LAOS_RING_3_USER,     5);
    laos_klog(k, "kernel", "LAOS v1.0 microkernel online (portable C99)");
}

void laos_klog(laos_kernel_t *k, const char *tag, const char *msg) {
    char *slot = k->dmesg[k->dmesg_head];
    snprintf(slot, 64, "[%s] %s", tag ? tag : "sys", msg ? msg : "");
    k->dmesg_head = (uint8_t)((k->dmesg_head + 1U) % LAOS_DMESG_LINES);
    if (k->dmesg_count < LAOS_DMESG_LINES) k->dmesg_count++;
}

int laos_proc_spawn(laos_kernel_t *k, uint16_t ppid, const char *name,
                    laos_ring_t ring, uint8_t prio) {
    for (size_t i = 0; i < LAOS_MAX_PROCS; i++) {
        if (k->procs[i].state == LAOS_PS_UNUSED) {
            laos_proc_t *p = &k->procs[i];
            p->pid = k->next_pid++;
            p->ppid = ppid;
            p->ring = ring;
            p->uid = (ring == LAOS_RING_0_KERNEL) ? 0 : (ring == LAOS_RING_1_SERVICE ? 100 : 1000);
            p->gid = p->uid;
            p->prio = prio;
            p->state = LAOS_PS_READY;
            snprintf(p->name, sizeof(p->name), "%s", name ? name : "proc");
            return (int)p->pid;
        }
    }
    return -1;
}

int laos_proc_kill(laos_kernel_t *k, uint16_t pid) {
    if (pid == 1U) return -2; /* cannot kill init */
    if (k->cur_ring > LAOS_RING_1_SERVICE) return -3; /* EACCES */
    for (size_t i = 0; i < LAOS_MAX_PROCS; i++) {
        if (k->procs[i].state != LAOS_PS_UNUSED && k->procs[i].pid == pid) {
            k->procs[i].state = LAOS_PS_UNUSED;
            return 0;
        }
    }
    return -1;
}

int laos_ipc_send(laos_kernel_t *k, uint16_t src, uint16_t dst,
                  const uint8_t *data, uint8_t len) {
    if (!data || len > 32U || k->ipc_count >= LAOS_MAX_IPC_MSGS) return -1;
    laos_ipc_msg_t *m = &k->ipc[k->ipc_tail];
    m->src_pid = src;
    m->dst_pid = dst;
    m->len = len;
    memcpy(m->data, data, len);
    k->ipc_tail = (uint8_t)((k->ipc_tail + 1U) % LAOS_MAX_IPC_MSGS);
    k->ipc_count++;
    return 0;
}

int laos_ipc_recv(laos_kernel_t *k, uint16_t dst, laos_ipc_msg_t *out) {
    if (!out || k->ipc_count == 0) return -1;
    for (uint8_t i = 0; i < k->ipc_count; i++) {
        uint8_t idx = (uint8_t)((k->ipc_head + i) % LAOS_MAX_IPC_MSGS);
        if (k->ipc[idx].dst_pid == dst) {
            *out = k->ipc[idx];
            /* Compact queue preserving order */
            for (uint8_t j = i; j + 1U < k->ipc_count; j++) {
                uint8_t a = (uint8_t)((k->ipc_head + j) % LAOS_MAX_IPC_MSGS);
                uint8_t b = (uint8_t)((k->ipc_head + j + 1U) % LAOS_MAX_IPC_MSGS);
                k->ipc[a] = k->ipc[b];
            }
            k->ipc_count--;
            k->ipc_tail = (uint8_t)((k->ipc_head + k->ipc_count) % LAOS_MAX_IPC_MSGS);
            return 0;
        }
    }
    return -1;
}

int laos_su(laos_kernel_t *k, laos_ring_t ring) {
    if (ring != LAOS_RING_0_KERNEL && ring != LAOS_RING_1_SERVICE && ring != LAOS_RING_3_USER) {
        return -1;
    }
    k->cur_ring = ring;
    k->cur_uid = (ring == LAOS_RING_0_KERNEL) ? 0 : (ring == LAOS_RING_1_SERVICE ? 100 : 1000);
    k->cur_gid = k->cur_uid;
    return 0;
}

uint64_t laos_uptime_ms(const laos_kernel_t *k) {
    uint64_t now = k->hal.tick_ms ? k->hal.tick_ms() : k->boot_ms;
    return (now >= k->boot_ms) ? (now - k->boot_ms) : 0ULL;
}
