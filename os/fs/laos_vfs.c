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

#include "laos_vfs.h"
#include <stdio.h>
#include <string.h>

static laos_inode_t *find_mut(laos_vfs_t *vfs, const char *path) {
    for (size_t i = 0; i < LAOS_MAX_INODES; i++) {
        if (vfs->inodes[i].type != LAOS_INO_FREE &&
            strcmp(vfs->inodes[i].path, path) == 0) {
            return &vfs->inodes[i];
        }
    }
    return NULL;
}

static laos_inode_t *alloc_ino(laos_vfs_t *vfs, laos_ino_type_t type,
                               const char *path, uint16_t uid, uint16_t mode) {
    if (!path || path[0] != '/' || strlen(path) >= LAOS_PATH_LEN) return NULL;
    if (find_mut(vfs, path)) return NULL;
    for (size_t i = 0; i < LAOS_MAX_INODES; i++) {
        if (vfs->inodes[i].type == LAOS_INO_FREE) {
            laos_inode_t *in = &vfs->inodes[i];
            memset(in, 0, sizeof(*in));
            in->type = type;
            in->uid = uid;
            in->gid = uid;
            in->mode = mode;
            snprintf(in->path, sizeof(in->path), "%s", path);
            return in;
        }
    }
    return NULL;
}

void laos_vfs_init(laos_vfs_t *vfs) {
    memset(vfs, 0, sizeof(*vfs));
    alloc_ino(vfs, LAOS_INO_DIR,  "/",              0, 0755);
    alloc_ino(vfs, LAOS_INO_DIR,  "/proc",          0, 0555);
    alloc_ino(vfs, LAOS_INO_DIR,  "/etc",           0, 0755);
    alloc_ino(vfs, LAOS_INO_DIR,  "/dev",           0, 0755);
    alloc_ino(vfs, LAOS_INO_DIR,  "/bin",           0, 0755);
    alloc_ino(vfs, LAOS_INO_DIR,  "/tmp",           0, 0777);
    alloc_ino(vfs, LAOS_INO_DIR,  "/home",          0, 0755);
    alloc_ino(vfs, LAOS_INO_DIR,  "/var",           0, 0755);
    alloc_ino(vfs, LAOS_INO_DEV,  "/dev/sx1278",    0, 0660);
    alloc_ino(vfs, LAOS_INO_DEV,  "/dev/uart0",     0, 0660);
    alloc_ino(vfs, LAOS_INO_DEV,  "/dev/i2c0",      0, 0660);

    laos_inode_t *h = alloc_ino(vfs, LAOS_INO_FILE, "/etc/hostname", 0, 0644);
    if (h) { const char *s = "laos-node\n"; h->size = (uint16_t)strlen(s); memcpy(h->data, s, h->size); }
    laos_inode_t *s = alloc_ino(vfs, LAOS_INO_FILE, "/etc/shadow", 0, 0600);
    if (s) { const char *k = "root:ring0:locked\n"; s->size = (uint16_t)strlen(k); memcpy(s->data, k, s->size); }
    laos_inode_t *m = alloc_ino(vfs, LAOS_INO_FILE, "/etc/motd", 0, 0644);
    if (m) { const char *t = "Welcome to LAOS v1.0 (Portable C99 Microkernel OS)\n"; m->size = (uint16_t)strlen(t); memcpy(m->data, t, m->size); }
}

const laos_inode_t *laos_vfs_find(const laos_vfs_t *vfs, const char *path) {
    for (size_t i = 0; i < LAOS_MAX_INODES; i++) {
        if (vfs->inodes[i].type != LAOS_INO_FREE &&
            strcmp(vfs->inodes[i].path, path) == 0) {
            return &vfs->inodes[i];
        }
    }
    return NULL;
}

int laos_vfs_check_perm(const laos_inode_t *ino, uint16_t uid, uint16_t req_rwx) {
    if (!ino) return 0;
    if (uid == 0) return 1; /* root (Ring 0) bypasses DAC */
    uint16_t bits = (uid == ino->uid) ? ((ino->mode >> 6) & 7U) : (ino->mode & 7U);
    return ((bits & req_rwx) == req_rwx) ? 1 : 0;
}

int laos_vfs_mkdir(laos_vfs_t *vfs, uint16_t uid, const char *path, uint16_t mode) {
    if (uid != 0 && strncmp(path, "/tmp/", 5) != 0 && strncmp(path, "/home/", 6) != 0) return -3;
    return alloc_ino(vfs, LAOS_INO_DIR, path, uid, mode) ? 0 : -1;
}

int laos_vfs_touch(laos_vfs_t *vfs, uint16_t uid, const char *path, uint16_t mode) {
    if (find_mut(vfs, path)) return 0;
    if (uid != 0 && strncmp(path, "/tmp/", 5) != 0 && strncmp(path, "/home/", 6) != 0) return -3;
    return alloc_ino(vfs, LAOS_INO_FILE, path, uid, mode) ? 0 : -1;
}

int laos_vfs_write(laos_vfs_t *vfs, uint16_t uid, const char *path,
                   const uint8_t *data, size_t len) {
    if (!data || len > LAOS_FILE_MAX) return -2;
    laos_inode_t *in = find_mut(vfs, path);
    if (!in) {
        if (laos_vfs_touch(vfs, uid, path, 0644) != 0) return -3; /* EACCES */
        in = find_mut(vfs, path);
    }
    if (!in || in->type != LAOS_INO_FILE) return -1;
    if (!laos_vfs_check_perm(in, uid, LAOS_PERM_W)) return -3; /* EACCES */
    memcpy(in->data, data, len);
    in->size = (uint16_t)len;
    return (int)len;
}

int laos_vfs_read(const laos_vfs_t *vfs, uint16_t uid, const char *path,
                  uint8_t *out, size_t cap) {
    const laos_inode_t *in = laos_vfs_find(vfs, path);
    if (!in) return -1;
    if (!laos_vfs_check_perm(in, uid, LAOS_PERM_R)) return -3; /* EACCES */
    size_t n = (in->size < cap) ? in->size : cap;
    memcpy(out, in->data, n);
    return (int)n;
}

int laos_vfs_rm(laos_vfs_t *vfs, uint16_t uid, const char *path) {
    laos_inode_t *in = find_mut(vfs, path);
    if (!in) return -1;
    if (strcmp(path, "/") == 0) return -3;
    if (!laos_vfs_check_perm(in, uid, LAOS_PERM_W)) return -3;
    in->type = LAOS_INO_FREE;
    return 0;
}

int laos_vfs_chmod(laos_vfs_t *vfs, uint16_t uid, const char *path, uint16_t mode) {
    laos_inode_t *in = find_mut(vfs, path);
    if (!in) return -1;
    if (uid != 0 && uid != in->uid) return -3;
    in->mode = (uint16_t)(mode & 0777U);
    return 0;
}
