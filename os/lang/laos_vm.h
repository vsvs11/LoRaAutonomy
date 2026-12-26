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

#ifndef LAOS_VM_H
#define LAOS_VM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * LAOS Portable Stack Bytecode VM & Mini-Assembler
 * Enables sending tiny (20-100 B) executable programs over LoRa and running
 * them safely inside a sandboxed VM (zero heap, step-limited).
 */
typedef enum {
    VM_OP_HALT  = 0x00,
    VM_OP_PUSH  = 0x01,  /* imm32 LE */
    VM_OP_POP   = 0x02,
    VM_OP_ADD   = 0x03,
    VM_OP_SUB   = 0x04,
    VM_OP_MUL   = 0x05,
    VM_OP_DIV   = 0x06,
    VM_OP_MOD   = 0x07,
    VM_OP_DUP   = 0x08,
    VM_OP_STORE = 0x09,  /* slot 1B (0..15) */
    VM_OP_LOAD  = 0x0A,  /* slot 1B (0..15) */
    VM_OP_PRINT = 0x0B,  /* pop & print int32 */
    VM_OP_JZ    = 0x0C,  /* addr 2B LE: jump if pop == 0 */
    VM_OP_JMP   = 0x0D,  /* addr 2B LE */
    VM_OP_LT    = 0x0E,  /* push (a < b) */
} laos_vm_op_t;

#define LAOS_VM_STACK_MAX  32U
#define LAOS_VM_REGS_MAX   16U

typedef struct {
    int32_t  stack[LAOS_VM_STACK_MAX];
    int32_t  regs[LAOS_VM_REGS_MAX];
    uint16_t sp;
    uint16_t pc;
    uint32_t steps;
    int32_t  last_out;
    int      has_out;
    char     out_buf[128];
    uint16_t out_len;
} laos_vm_t;

/** Assemble semicolon/newline separated mnemonics into compact bytecode.
 *  Example: "PUSH 6; PUSH 7; MUL; PRINT; HALT"
 *  Returns bytecode length, or -1 on syntax error. */
int laos_vm_assemble(const char *src, uint8_t *out, size_t out_cap);

/** Execute bytecode inside sandbox (max_steps prevents infinite loops).
 *  Returns 0 on HALT, negative on fault (stack/div0/timeout/bad opcode). */
int laos_vm_run(laos_vm_t *vm, const uint8_t *code, size_t code_len, uint32_t max_steps);

#ifdef __cplusplus
}
#endif

#endif /* LAOS_VM_H */
