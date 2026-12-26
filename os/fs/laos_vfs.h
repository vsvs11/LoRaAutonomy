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

#ifndef LAOS_VFS_H
#define LAOS_VFS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LAOS_MAX_INODES   48U
#define LAOS_PATH_LEN     48U
#define LAOS_FILE_MAX     256U

/* POSIX permission bits */
#define LAOS_PERM_R  4U
#define LAOS_PERM_W  2U
#define LAOS_PERM_X  1U

typedef enum {
    LAOS_INO_FREE = 0,
    LAOS_INO_DIR  = 1,
    LAOS_INO_FILE = 2,
    LAOS_INO_DEV  = 3,
} laos_ino_type_t;

typedef struct {
    laos_ino_type_t type;
    char            path[LAOS_PATH_LEN];
    uint16_t        uid;
    uint16_t        gid;
    uint16_t        mode;   /* octal e.g. 0755, 0644, 0600 */
    uint16_t        size;
    uint8_t         data[LAOS_FILE_MAX];
} laos_inode_t;

typedef struct {
    laos_inode_t inodes[LAOS_MAX_INODES];
} laos_vfs_t;

void laos_vfs_init(laos_vfs_t *vfs);
int  laos_vfs_check_perm(const laos_inode_t *ino, uint16_t uid, uint16_t req_rwx);
int  laos_vfs_mkdir(laos_vfs_t *vfs, uint16_t uid, const char *path, uint16_t mode);
int  laos_vfs_touch(laos_vfs_t *vfs, uint16_t uid, const char *path, uint16_t mode);
int  laos_vfs_write(laos_vfs_t *vfs, uint16_t uid, const char *path,
                    const uint8_t *data, size_t len);
int  laos_vfs_read(const laos_vfs_t *vfs, uint16_t uid, const char *path,
                   uint8_t *out, size_t cap);
int  laos_vfs_rm(laos_vfs_t *vfs, uint16_t uid, const char *path);
int  laos_vfs_chmod(laos_vfs_t *vfs, uint16_t uid, const char *path, uint16_t mode);
const laos_inode_t *laos_vfs_find(const laos_vfs_t *vfs, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* LAOS_VFS_H */
