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

#include "laos_vm.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put_i32(uint8_t *p, int32_t v) {
    uint32_t u = (uint32_t)v;
    p[0] = (uint8_t)(u & 0xFFU);
    p[1] = (uint8_t)((u >> 8) & 0xFFU);
    p[2] = (uint8_t)((u >> 16) & 0xFFU);
    p[3] = (uint8_t)((u >> 24) & 0xFFU);
}

static int32_t get_i32(const uint8_t *p) {
    uint32_t u = ((uint32_t)p[0]) | ((uint32_t)p[1] << 8) |
                 ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return (int32_t)u;
}

int laos_vm_assemble(const char *src, uint8_t *out, size_t out_cap) {
    if (!src || !out) return -1;
    size_t pos = 0;
    const char *p = src;
    while (*p) {
        while (*p && (isspace((unsigned char)*p) || *p == ';')) p++;
        if (!*p) break;
        char op[16] = {0};
        size_t oi = 0;
        while (*p && !isspace((unsigned char)*p) && *p != ';' && oi < 15) {
            op[oi++] = (char)toupper((unsigned char)*p++);
        }
        while (*p && (*p == ' ' || *p == '\t')) p++;

        if (strcmp(op, "HALT") == 0) {
            if (pos + 1 > out_cap) return -1;
            out[pos++] = VM_OP_HALT;
        } else if (strcmp(op, "PUSH") == 0) {
            char *end = NULL;
            long val = strtol(p, &end, 0);
            if (end == p || pos + 5 > out_cap) return -1;
            out[pos++] = VM_OP_PUSH;
            put_i32(out + pos, (int32_t)val);
            pos += 4;
            p = end;
        } else if (strcmp(op, "STORE") == 0 || strcmp(op, "LOAD") == 0) {
            char *end = NULL;
            long slot = strtol(p, &end, 0);
            if (end == p || slot < 0 || slot >= (long)LAOS_VM_REGS_MAX || pos + 2 > out_cap) return -1;
            out[pos++] = (strcmp(op, "STORE") == 0) ? VM_OP_STORE : VM_OP_LOAD;
            out[pos++] = (uint8_t)slot;
            p = end;
        } else if (strcmp(op, "JMP") == 0 || strcmp(op, "JZ") == 0) {
            char *end = NULL;
            long addr = strtol(p, &end, 0);
            if (end == p || addr < 0 || addr > 65535 || pos + 3 > out_cap) return -1;
            out[pos++] = (strcmp(op, "JMP") == 0) ? VM_OP_JMP : VM_OP_JZ;
            out[pos++] = (uint8_t)(addr & 0xFF);
            out[pos++] = (uint8_t)((addr >> 8) & 0xFF);
            p = end;
        } else if (strcmp(op, "POP") == 0)   { if (pos + 1 > out_cap) return -1; out[pos++] = VM_OP_POP; }
        else if (strcmp(op, "ADD") == 0)     { if (pos + 1 > out_cap) return -1; out[pos++] = VM_OP_ADD; }
        else if (strcmp(op, "SUB") == 0)     { if (pos + 1 > out_cap) return -1; out[pos++] = VM_OP_SUB; }
        else if (strcmp(op, "MUL") == 0)     { if (pos + 1 > out_cap) return -1; out[pos++] = VM_OP_MUL; }
        else if (strcmp(op, "DIV") == 0)     { if (pos + 1 > out_cap) return -1; out[pos++] = VM_OP_DIV; }
        else if (strcmp(op, "MOD") == 0)     { if (pos + 1 > out_cap) return -1; out[pos++] = VM_OP_MOD; }
        else if (strcmp(op, "DUP") == 0)     { if (pos + 1 > out_cap) return -1; out[pos++] = VM_OP_DUP; }
        else if (strcmp(op, "LT") == 0)      { if (pos + 1 > out_cap) return -1; out[pos++] = VM_OP_LT; }
        else if (strcmp(op, "PRINT") == 0)   { if (pos + 1 > out_cap) return -1; out[pos++] = VM_OP_PRINT; }
        else return -1;
    }
    return (int)pos;
}

int laos_vm_run(laos_vm_t *vm, const uint8_t *code, size_t code_len, uint32_t max_steps) {
    if (!vm || !code) return -1;
    memset(vm, 0, sizeof(*vm));
    while (vm->pc < code_len) {
        if (++vm->steps > max_steps) return -9; /* step limit exceeded */
        uint8_t op = code[vm->pc++];
        switch (op) {
            case VM_OP_HALT:
                return 0;
            case VM_OP_PUSH:
                if (vm->pc + 4U > code_len || vm->sp >= LAOS_VM_STACK_MAX) return -2;
                vm->stack[vm->sp++] = get_i32(code + vm->pc);
                vm->pc += 4;
                break;
            case VM_OP_POP:
                if (vm->sp < 1U) return -3;
                vm->sp--;
                break;
            case VM_OP_DUP:
                if (vm->sp < 1U || vm->sp >= LAOS_VM_STACK_MAX) return -2;
                vm->stack[vm->sp] = vm->stack[vm->sp - 1U];
                vm->sp++;
                break;
            case VM_OP_ADD:
            case VM_OP_SUB:
            case VM_OP_MUL:
            case VM_OP_DIV:
            case VM_OP_MOD:
            case VM_OP_LT: {
                if (vm->sp < 2U) return -3;
                int32_t b = vm->stack[--vm->sp];
                int32_t a = vm->stack[--vm->sp];
                int32_t r = 0;
                if (op == VM_OP_ADD) r = a + b;
                else if (op == VM_OP_SUB) r = a - b;
                else if (op == VM_OP_MUL) r = a * b;
                else if (op == VM_OP_LT)  r = (a < b) ? 1 : 0;
                else if (op == VM_OP_DIV) { if (b == 0) return -4; r = a / b; }
                else if (op == VM_OP_MOD) { if (b == 0) return -4; r = a % b; }
                vm->stack[vm->sp++] = r;
                break;
            }
            case VM_OP_STORE:
                if (vm->pc + 1U > code_len || vm->sp < 1U) return -3;
                { uint8_t s = code[vm->pc++]; if (s >= LAOS_VM_REGS_MAX) return -5; vm->regs[s] = vm->stack[--vm->sp]; }
                break;
            case VM_OP_LOAD:
                if (vm->pc + 1U > code_len || vm->sp >= LAOS_VM_STACK_MAX) return -2;
                { uint8_t s = code[vm->pc++]; if (s >= LAOS_VM_REGS_MAX) return -5; vm->stack[vm->sp++] = vm->regs[s]; }
                break;
            case VM_OP_JMP:
                if (vm->pc + 2U > code_len) return -5;
                vm->pc = (uint16_t)((uint16_t)code[vm->pc] | ((uint16_t)code[vm->pc + 1U] << 8));
                break;
            case VM_OP_JZ: {
                if (vm->pc + 2U > code_len || vm->sp < 1U) return -3;
                uint16_t addr = (uint16_t)((uint16_t)code[vm->pc] | ((uint16_t)code[vm->pc + 1U] << 8));
                vm->pc += 2;
                if (vm->stack[--vm->sp] == 0) vm->pc = addr;
                break;
            }
            case VM_OP_PRINT: {
                if (vm->sp < 1U) return -3;
                int32_t v = vm->stack[--vm->sp];
                vm->last_out = v;
                vm->has_out = 1;
                if (vm->out_len < sizeof(vm->out_buf) - 16U) {
                    vm->out_len += (uint16_t)snprintf(vm->out_buf + vm->out_len,
                                                      sizeof(vm->out_buf) - vm->out_len,
                                                      "%ld\n", (long)v);
                }
                break;
            }
            default:
                return -8; /* illegal opcode */
        }
    }
    return 0;
}
