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

#ifndef LAOS_VFS_V2_H
#define LAOS_VFS_V2_H

#include <stddef.h>
#include <stdint.h>
#include "laos/syscall.h"

#ifdef __cplusplus
extern "C" {
#endif

#define VFS_MAX_INODES     48U
#define VFS_MAX_OPEN_FILES 32U
#define VFS_MAX_FDS        16U
#define VFS_MAX_PIPES       8U
#define VFS_PIPE_CAP      256U
#define VFS_PATH_LEN       48U
#define VFS_DATA_CAP      512U

typedef enum {
    VFS_FREE = 0,
    VFS_DIR  = 1,
    VFS_REG  = 2,
    VFS_CHAR = 3,
    VFS_PROC = 4,
    VFS_PIPE = 5,
} vfs_type_t;

struct vfs_inode;
struct vfs_file;

/* Polymorphic file operations vtable (just like Linux struct file_operations) */
typedef struct vfs_file_ops {
    int (*read)(struct vfs_file *f, void *buf, size_t count);
    int (*write)(struct vfs_file *f, const void *buf, size_t count);
    int (*ioctl)(struct vfs_file *f, uint32_t req, void *arg);
    int (*close)(struct vfs_file *f);
} vfs_file_ops_t;

typedef struct vfs_inode {
    vfs_type_t            type;
    char                  path[VFS_PATH_LEN];
    uint16_t              uid;
    uint16_t              gid;
    uint16_t              mode;
    uint32_t              size;
    const vfs_file_ops_t *ops;
    void                 *priv;          /* backend pointer (pipe, proc fn, dev ctx) */
    uint8_t               data[VFS_DATA_CAP];
} vfs_inode_t;

typedef struct vfs_file {
    uint8_t       in_use;
    uint16_t      flags;
    uint32_t      offset;
    uint16_t      refcnt;
    vfs_inode_t  *inode;
} vfs_file_t;

typedef struct {
    uint8_t  in_use;
    uint16_t r_pos;
    uint16_t w_pos;
    uint16_t count;
    uint8_t  buf[VFS_PIPE_CAP];
    vfs_inode_t inode;
} vfs_pipe_t;

/* Real runtime kernel state (zero heap, static pools) */
typedef struct {
    uint16_t    cur_pid;
    uint16_t    cur_uid;
    uint16_t    cur_gid;
    uint8_t     cur_ring;
    int         last_errno;
    vfs_inode_t inodes[VFS_MAX_INODES];
    vfs_file_t  ofiles[VFS_MAX_OPEN_FILES];
    vfs_pipe_t  pipes[VFS_MAX_PIPES];
    int         fd_tab[VFS_MAX_FDS]; /* maps fd -> index in ofiles[] or -1 */
    char        stdout_capture[1024];
    size_t      stdout_cap_len;
} laos_v2_kernel_t;

extern laos_v2_kernel_t g_k;

void vfs_v2_init(void);
int  vfs_v2_register_node(const char *path, vfs_type_t type, uint16_t uid,
                          uint16_t mode, const vfs_file_ops_t *ops, void *priv);
int  vfs_v2_perm_ok(const vfs_inode_t *in, uint16_t uid, uint16_t rwx);
int  vfs_v2_alloc_fd(vfs_file_t *of);
vfs_file_t *vfs_v2_get_file(int fd);

#ifdef __cplusplus
}
#endif

#endif /* LAOS_VFS_V2_H */
