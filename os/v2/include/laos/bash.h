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

#ifndef LAOS_BASH_H
#define LAOS_BASH_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BASH_MAX_VARS       32U
#define BASH_VAR_NAME_LEN   24U
#define BASH_VAR_VAL_LEN    128U

#define BASH_MAX_ALIASES    16U
#define BASH_ALIAS_VAL_LEN  64U

#define BASH_MAX_FUNCS      12U
#define BASH_FUNC_BODY_LEN  256U

#define BASH_MAX_ARGS       16U
#define BASH_MAX_HISTORY    16U
#define BASH_HIST_LEN       128U

#define BASH_MAX_DEPTH      8U

typedef int (*laos_main_fn)(int argc, char **argv);

typedef struct {
    uint8_t used;
    uint8_t exported;
    char    name[BASH_VAR_NAME_LEN];
    char    val[BASH_VAR_VAL_LEN];
} bash_var_t;

typedef struct {
    uint8_t used;
    char    name[BASH_VAR_NAME_LEN];
    char    val[BASH_ALIAS_VAL_LEN];
} bash_alias_t;

typedef struct {
    uint8_t used;
    char    name[BASH_VAR_NAME_LEN];
    char    body[BASH_FUNC_BODY_LEN];
} bash_func_t;

typedef struct {
    int          initialized;
    int          last_status;
    int          should_exit;
    int          exit_code;
    int          in_return;
    int          return_code;
    int          loop_break;
    int          loop_continue;
    int          depth;

    char         cwd[64];
    int          pos_argc;
    char         pos_argv[10][64];

    bash_var_t   vars[BASH_MAX_VARS];
    bash_alias_t aliases[BASH_MAX_ALIASES];
    bash_func_t  funcs[BASH_MAX_FUNCS];

    char         history[BASH_MAX_HISTORY][BASH_HIST_LEN];
    size_t       hist_count;
} bash_state_t;

extern bash_state_t g_bash;

/* External resolver into /bin executable table (bin/shell.c) */
laos_main_fn laos_resolve_bin(const char *name);
int          laos_list_bins(const char **out, int max_n);

/* Core lifecycle & execution */
void bash_init(void);
int  bash_exec(const char *script);
int  bash_exec_file(const char *path, int argc, char **argv);
int  bash_exec_capture(const char *cmd, char *out, size_t cap);

/* Variable, alias, function helpers (bash_vars.c) */
const char *bash_get_var(const char *name);
int         bash_set_var(const char *name, const char *val, int exported);
int         bash_unset_var(const char *name);
const char *bash_get_alias(const char *name);
int         bash_set_alias(const char *name, const char *val);
int         bash_unset_alias(const char *name);
const char *bash_get_func(const char *name);
int         bash_set_func(const char *name, const char *body);
void        bash_hist_push(const char *line);

/* Expansions: $VAR, ${VAR:-def}, ${#VAR}, $((expr)), $(cmd), quotes */
long bash_eval_arith(const char *expr, int *ok);
int  bash_expand_word(const char *src, char *dst, size_t cap);
void bash_resolve_path(const char *in, char *out, size_t cap);

/* Builtins table dispatch (bash_builtins.c) */
typedef int (*bash_builtin_fn)(int argc, char **argv);
bash_builtin_fn bash_resolve_builtin(const char *name);

/* Program entry point when invoked as `bash` from /bin */
int prog_bash(int argc, char **argv);

#ifdef __cplusplus
}
#endif

#endif /* LAOS_BASH_H */
