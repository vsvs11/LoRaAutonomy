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

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "laos_boot.h"
#include "laos_kernel.h"
#include "laos_vfs.h"
#include "laos_vm.h"
#include "dingrid/dg_crypto.h"
#include "dingrid/dg_compress.h"

static uint64_t s_fake_ms = 1000;
static uint64_t fake_tick(void) { return s_fake_ms; }

static void build_signed_img(uint8_t *out, size_t *out_len, uint32_t ver,
                             const uint8_t auth_key[16], const uint8_t *pay, size_t plen) {
    laos_img_hdr_t h;
    h.magic = LAOS_BOOT_MAGIC;
    h.version = ver;
    h.payload_len = (uint32_t)plen;
    h.payload_crc32 = laos_crc32(pay, plen);
    uint64_t tag = dg_siphash24(auth_key, pay, plen) ^ ver;
    for (int i = 0; i < 8; i++) h.mac[i] = (uint8_t)((tag >> (i * 8)) & 0xFFU);
    memcpy(out, &h, sizeof(h));
    memcpy(out + sizeof(h), pay, plen);
    *out_len = sizeof(h) + plen;
}

static void test_bootloader_ab_and_security(void) {
    laos_boot_ctrl_t bc;
    laos_boot_init(&bc, 10);
    const uint8_t key[16] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
    const uint8_t fw11[] = "LAOS_KERNEL_V11_ARM_RISCV_XTENSA_POSIX";
    uint8_t img[128];
    size_t ilen = 0;

    /* Valid v11 image stages to slot 1 */
    build_signed_img(img, &ilen, 11, key, fw11, sizeof(fw11));
    assert(laos_boot_stage_ota(&bc, key, img, ilen) == 1);
    assert(laos_boot_select_slot(&bc) == 1);
    assert(laos_boot_select_slot(&bc) == 1);
    assert(laos_boot_select_slot(&bc) == 1);
    /* 4th boot without confirm triggers AUTO-ROLLBACK to slot 0! */
    assert(laos_boot_select_slot(&bc) == 0);
    assert(bc.slots[1].state == LAOS_SLOT_BAD);

    /* Anti-rollback: v9 must be rejected */
    build_signed_img(img, &ilen, 9, key, fw11, sizeof(fw11));
    assert(laos_boot_verify_image(&bc, key, img, ilen) == -3);

    /* Tampered payload: CRC mismatch must be rejected */
    build_signed_img(img, &ilen, 12, key, fw11, sizeof(fw11));
    img[sizeof(laos_img_hdr_t) + 2] ^= 0xFFU;
    assert(laos_boot_verify_image(&bc, key, img, ilen) == -5);

    /* Bad signature: valid CRC, wrong key must be rejected */
    const uint8_t bad_key[16] = {9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,9};
    build_signed_img(img, &ilen, 12, bad_key, fw11, sizeof(fw11));
    assert(laos_boot_verify_image(&bc, key, img, ilen) == -6);

    /* Confirm v12 advances min_allowed_version */
    build_signed_img(img, &ilen, 12, key, fw11, sizeof(fw11));
    assert(laos_boot_stage_ota(&bc, key, img, ilen) == 1);
    assert(laos_boot_select_slot(&bc) == 1);
    laos_boot_confirm(&bc);
    assert(bc.min_allowed_version == 12 && bc.slots[1].state == LAOS_SLOT_VALID);
    printf("[PASS] Bootloader A/B: signed OTA, anti-rollback, tamper reject, auto-rollback OK\n");
}

static void test_kernel_procs_ipc_and_rings(void) {
    laos_hal_t hal = { .tick_ms = fake_tick };
    laos_kernel_t k;
    laos_kernel_init(&k, &hal);
    s_fake_ms += 2500;
    assert(laos_uptime_ms(&k) == 2500ULL);

    /* Init PID 1 cannot be killed */
    assert(laos_proc_kill(&k, 1) == -2);

    /* IPC mailbox ordering */
    const uint8_t m1[] = "PING";
    const uint8_t m2[] = "DATA";
    assert(laos_ipc_send(&k, 2, 5, m1, 4) == 0);
    assert(laos_ipc_send(&k, 3, 5, m2, 4) == 0);
    laos_ipc_msg_t rx;
    assert(laos_ipc_recv(&k, 5, &rx) == 0 && memcmp(rx.data, "PING", 4) == 0);
    assert(laos_ipc_recv(&k, 5, &rx) == 0 && memcmp(rx.data, "DATA", 4) == 0);
    assert(laos_ipc_recv(&k, 5, &rx) == -1);

    /* Privilege rings: Ring 3 cannot kill service process */
    int p = laos_proc_spawn(&k, 1, "worker", LAOS_RING_3_USER, 3);
    assert(p > 5);
    assert(laos_su(&k, LAOS_RING_3_USER) == 0);
    assert(laos_proc_kill(&k, (uint16_t)p) == -3); /* EACCES */
    assert(laos_su(&k, LAOS_RING_0_KERNEL) == 0);
    assert(laos_proc_kill(&k, (uint16_t)p) == 0);
    printf("[PASS] Microkernel: HAL, PID/PPID, IPC mailbox, Ring 0/1/3 kill protection OK\n");
}

static void test_vfs_dac_permissions(void) {
    laos_vfs_t vfs;
    laos_vfs_init(&vfs);
    uint8_t buf[64];

    /* Root (uid=0) reads /etc/shadow (0600) */
    assert(laos_vfs_read(&vfs, 0, "/etc/shadow", buf, sizeof(buf)) > 0);
    /* User (uid=1000) CANNOT read /etc/shadow or write /etc/hostname */
    assert(laos_vfs_read(&vfs, 1000, "/etc/shadow", buf, sizeof(buf)) == -3);
    assert(laos_vfs_write(&vfs, 1000, "/etc/hostname", (const uint8_t *)"hack", 4) == -3);
    /* User CAN create/write/read/chmod/rm in /tmp/ */
    const uint8_t data[] = "hello-laos";
    assert(laos_vfs_write(&vfs, 1000, "/tmp/test.txt", data, sizeof(data)) == (int)sizeof(data));
    assert(laos_vfs_read(&vfs, 1000, "/tmp/test.txt", buf, sizeof(buf)) == (int)sizeof(data));
    assert(memcmp(buf, data, sizeof(data)) == 0);
    /* User chmod 0600 blocks another user (uid=2000) */
    assert(laos_vfs_chmod(&vfs, 1000, "/tmp/test.txt", 0600) == 0);
    assert(laos_vfs_read(&vfs, 2000, "/tmp/test.txt", buf, sizeof(buf)) == -3);
    assert(laos_vfs_rm(&vfs, 1000, "/tmp/test.txt") == 0);
    /* Cannot delete / */
    assert(laos_vfs_rm(&vfs, 0, "/") == -3);
    printf("[PASS] UNIX VFS: /proc /etc /dev /tmp, rwxr-xr-x DAC, EACCES, chmod/rm OK\n");
}

static void test_vm_compiler_and_sandbox(void) {
    uint8_t code[64];
    int n = laos_vm_assemble("PUSH 6; PUSH 7; MUL; STORE 0; LOAD 0; PUSH 100; ADD; PRINT; HALT",
                             code, sizeof(code));
    assert(n > 0 && n <= 32);
    laos_vm_t vm;
    assert(laos_vm_run(&vm, code, (size_t)n, 1000) == 0);
    assert(vm.has_out && vm.last_out == 142);
    int32_t saved_out = vm.last_out;
    int saved_len = n;

    /* Sandbox: divide by zero caught */
    n = laos_vm_assemble("PUSH 5; PUSH 0; DIV; HALT", code, sizeof(code));
    assert(laos_vm_run(&vm, code, (size_t)n, 100) == -4);

    /* Sandbox: infinite loop stopped by max_steps */
    n = laos_vm_assemble("JMP 0", code, sizeof(code));
    assert(laos_vm_run(&vm, code, (size_t)n, 50) == -9);
    printf("[PASS] LAOS Bytecode VM: asm 6*7+100=%ld (%d B!), div0/loop sandbox OK\n",
           (long)saved_out, saved_len);
}

int main(void) {
    printf("=== LAOS v1.0 Standalone OS Verification (Zero PlatformIO/ESP-IDF) ===\n");
    test_bootloader_ab_and_security();
    test_kernel_procs_ipc_and_rings();
    test_vfs_dac_permissions();
    test_vm_compiler_and_sandbox();
    printf("ALL LAOS OS TESTS PASSED.\n");
    return 0;
}
