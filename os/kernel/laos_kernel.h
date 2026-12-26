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

#ifndef LAOS_KERNEL_H
#define LAOS_KERNEL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LAOS_MAX_PROCS     16U
#define LAOS_MAX_IPC_MSGS  16U
#define LAOS_DMESG_LINES   24U
#define LAOS_NAME_LEN      16U

typedef enum {
    LAOS_RING_0_KERNEL  = 0,
    LAOS_RING_1_SERVICE = 1,
    LAOS_RING_3_USER    = 3,
} laos_ring_t;

typedef enum {
    LAOS_PS_UNUSED = 0,
    LAOS_PS_READY  = 1,
    LAOS_PS_RUN    = 2,
    LAOS_PS_SLEEP  = 3,
    LAOS_PS_ZOMBIE = 4,
} laos_proc_state_t;

typedef struct {
    uint16_t          pid;
    uint16_t          ppid;
    uint16_t          uid;
    uint16_t          gid;
    laos_ring_t       ring;
    uint8_t           prio;
    laos_proc_state_t state;
    char              name[LAOS_NAME_LEN];
} laos_proc_t;

typedef struct {
    uint16_t src_pid;
    uint16_t dst_pid;
    uint8_t  len;
    uint8_t  data[32];
} laos_ipc_msg_t;

typedef struct {
    uint64_t (*tick_ms)(void);
    int      (*rf_tx)(const uint8_t *buf, size_t len, uint32_t freq_hz);
    int      (*rf_set_freq)(uint32_t freq_hz);
    void     (*reboot)(void);
} laos_hal_t;

typedef struct {
    laos_hal_t     hal;
    laos_proc_t    procs[LAOS_MAX_PROCS];
    uint16_t       next_pid;
    laos_ring_t    cur_ring;
    uint16_t       cur_uid;
    uint16_t       cur_gid;
    laos_ipc_msg_t ipc[LAOS_MAX_IPC_MSGS];
    uint8_t        ipc_head;
    uint8_t        ipc_tail;
    uint8_t        ipc_count;
    char           dmesg[LAOS_DMESG_LINES][64];
    uint8_t        dmesg_head;
    uint8_t        dmesg_count;
    uint64_t       boot_ms;
} laos_kernel_t;

void     laos_kernel_init(laos_kernel_t *k, const laos_hal_t *hal);
void     laos_klog(laos_kernel_t *k, const char *tag, const char *msg);
int      laos_proc_spawn(laos_kernel_t *k, uint16_t ppid, const char *name,
                         laos_ring_t ring, uint8_t prio);
int      laos_proc_kill(laos_kernel_t *k, uint16_t pid);
int      laos_ipc_send(laos_kernel_t *k, uint16_t src, uint16_t dst,
                       const uint8_t *data, uint8_t len);
int      laos_ipc_recv(laos_kernel_t *k, uint16_t dst, laos_ipc_msg_t *out);
int      laos_su(laos_kernel_t *k, laos_ring_t ring);
uint64_t laos_uptime_ms(const laos_kernel_t *k);

#ifdef __cplusplus
}
#endif

#endif /* LAOS_KERNEL_H */
