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

#include "laos/vfs.h"
#include "laos/errno.h"
#include <stdio.h>
#include <string.h>

laos_v2_kernel_t g_k;

const char *laos_strerror(int err) {
    if (err < 0) err = -err;
    switch (err) {
        case LAOS_OK:      return "Success";
        case LAOS_EPERM:   return "Operation not permitted";
        case LAOS_ENOENT:  return "No such file or directory";
        case LAOS_ESRCH:   return "No such process";
        case LAOS_EIO:     return "Input/output error";
        case LAOS_EBADF:   return "Bad file descriptor";
        case LAOS_ENOMEM:  return "Cannot allocate memory";
        case LAOS_EACCES:  return "Permission denied";
        case LAOS_EEXIST:  return "File exists";
        case LAOS_ENOTDIR: return "Not a directory";
        case LAOS_EISDIR:  return "Is a directory";
        case LAOS_EINVAL:  return "Invalid argument";
        case LAOS_EMFILE:  return "Too many open files";
        case LAOS_ENOSPC:  return "No space left on device";
        case LAOS_EPIPE:   return "Broken pipe";
        case LAOS_ENOSYS:  return "Function not implemented";
        default:           return "Unknown error";
    }
}

/* ---- tmpfs (regular file) vtable ---- */
static int tmpfs_read(vfs_file_t *f, void *buf, size_t count) {
    vfs_inode_t *in = f->inode;
    if (f->offset >= in->size) return 0; /* EOF */
    size_t avail = in->size - f->offset;
    size_t n = (count < avail) ? count : avail;
    memcpy(buf, in->data + f->offset, n);
    f->offset += (uint32_t)n;
    return (int)n;
}

static int tmpfs_write(vfs_file_t *f, const void *buf, size_t count) {
    vfs_inode_t *in = f->inode;
    if (f->flags & LAOS_O_APPEND) f->offset = in->size;
    if (f->offset + count > VFS_DATA_CAP) return -LAOS_ENOSPC;
    memcpy(in->data + f->offset, buf, count);
    f->offset += (uint32_t)count;
    if (f->offset > in->size) in->size = f->offset;
    return (int)count;
}

const vfs_file_ops_t g_tmpfs_ops = {
    .read = tmpfs_read, .write = tmpfs_write, .ioctl = NULL, .close = NULL
};

/* ---- /dev/null & /dev/zero vtables ---- */
static int dev_null_read(vfs_file_t *f, void *buf, size_t count) { (void)f; (void)buf; (void)count; return 0; }
static int dev_null_write(vfs_file_t *f, const void *buf, size_t count) { (void)f; (void)buf; return (int)count; }
static int dev_zero_read(vfs_file_t *f, void *buf, size_t count) { (void)f; memset(buf, 0, count); return (int)count; }

static const vfs_file_ops_t g_dev_null_ops = { .read = dev_null_read, .write = dev_null_write };
static const vfs_file_ops_t g_dev_zero_ops = { .read = dev_zero_read, .write = dev_null_write };

/* ---- /dev/console vtable ---- */
static int console_write(vfs_file_t *f, const void *buf, size_t count) {
    (void)f;
    const char *s = (const char *)buf;
    for (size_t i = 0; i < count; i++) {
        if (g_k.stdout_cap_len + 1U < sizeof(g_k.stdout_capture)) {
            g_k.stdout_capture[g_k.stdout_cap_len++] = s[i];
            g_k.stdout_capture[g_k.stdout_cap_len] = '\0';
        }
    }
    return (int)count;
}
static const vfs_file_ops_t g_console_ops = { .read = NULL, .write = console_write };

/* ---- /proc dynamic generators via vtable ---- */
typedef int (*proc_gen_fn_t)(char *out, size_t cap);

static int proc_gen_version(char *out, size_t cap) {
    return snprintf(out, cap, "LAOS v2.0.0 POSIX-subset (C99, zero-heap, syscall ABI)\n");
}
static int proc_gen_id(char *out, size_t cap) {
    return snprintf(out, cap, "pid=%u uid=%u gid=%u ring=%u\n",
                    g_k.cur_pid, g_k.cur_uid, g_k.cur_gid, g_k.cur_ring);
}
static int proc_read(vfs_file_t *f, void *buf, size_t count) {
    proc_gen_fn_t gen = (proc_gen_fn_t)(uintptr_t)f->inode->priv;
    if (!gen) return -LAOS_EIO;
    char tmp[256];
    int total = gen(tmp, sizeof(tmp));
    if (total < 0) return -LAOS_EIO;
    if (f->offset >= (uint32_t)total) return 0;
    size_t avail = (size_t)total - f->offset;
    size_t n = (count < avail) ? count : avail;
    memcpy(buf, tmp + f->offset, n);
    f->offset += (uint32_t)n;
    return (int)n;
}
static const vfs_file_ops_t g_proc_ops = { .read = proc_read, .write = NULL };

/* ---- Anonymous UNIX pipe vtable ---- */
static int pipe_read(vfs_file_t *f, void *buf, size_t count) {
    vfs_pipe_t *p = (vfs_pipe_t *)f->inode->priv;
    if (!p) return -LAOS_EPIPE;
    uint8_t *dst = (uint8_t *)buf;
    size_t n = 0;
    while (n < count && p->count > 0) {
        dst[n++] = p->buf[p->r_pos];
        p->r_pos = (uint16_t)((p->r_pos + 1U) % VFS_PIPE_CAP);
        p->count--;
    }
    return (int)n;
}
static int pipe_write(vfs_file_t *f, const void *buf, size_t count) {
    vfs_pipe_t *p = (vfs_pipe_t *)f->inode->priv;
    if (!p) return -LAOS_EPIPE;
    const uint8_t *src = (const uint8_t *)buf;
    size_t n = 0;
    while (n < count && p->count < VFS_PIPE_CAP) {
        p->buf[p->w_pos] = src[n++];
        p->w_pos = (uint16_t)((p->w_pos + 1U) % VFS_PIPE_CAP);
        p->count++;
    }
    return (int)n;
}
const vfs_file_ops_t g_pipe_ops = { .read = pipe_read, .write = pipe_write };

/* ---- RF device ioctl stub (portable driver registration point) ---- */
static uint32_t s_rf_freq_hz = 433875000UL;
static int rf_ioctl(vfs_file_t *f, uint32_t req, void *arg) {
    (void)f;
    if (req == 1U && arg) { s_rf_freq_hz = *(const uint32_t *)arg; return 0; }
    if (req == 2U && arg) { *(uint32_t *)arg = s_rf_freq_hz; return 0; }
    return -LAOS_EINVAL;
}
static const vfs_file_ops_t g_rf_ops = { .read = dev_null_read, .write = dev_null_write, .ioctl = rf_ioctl };

int vfs_v2_perm_ok(const vfs_inode_t *in, uint16_t uid, uint16_t rwx) {
    if (!in) return 0;
    if (uid == 0) return 1;
    uint16_t bits = (uid == in->uid) ? ((in->mode >> 6) & 7U) : (in->mode & 7U);
    return ((bits & rwx) == rwx) ? 1 : 0;
}

int vfs_v2_register_node(const char *path, vfs_type_t type, uint16_t uid,
                         uint16_t mode, const vfs_file_ops_t *ops, void *priv) {
    if (!path || path[0] != '/' || strlen(path) >= VFS_PATH_LEN) return -LAOS_EINVAL;
    for (size_t i = 0; i < VFS_MAX_INODES; i++) {
        if (g_k.inodes[i].type != VFS_FREE && strcmp(g_k.inodes[i].path, path) == 0) {
            return -LAOS_EEXIST;
        }
    }
    for (size_t i = 0; i < VFS_MAX_INODES; i++) {
        if (g_k.inodes[i].type == VFS_FREE) {
            vfs_inode_t *in = &g_k.inodes[i];
            memset(in, 0, sizeof(*in));
            in->type = type;
            in->uid = uid;
            in->gid = uid;
            in->mode = mode;
            in->ops = ops;
            in->priv = priv;
            snprintf(in->path, sizeof(in->path), "%s", path);
            return 0;
        }
    }
    return -LAOS_ENOSPC;
}

static vfs_file_t *alloc_open_file(vfs_inode_t *in, uint16_t flags) {
    for (size_t i = 0; i < VFS_MAX_OPEN_FILES; i++) {
        if (!g_k.ofiles[i].in_use) {
            vfs_file_t *of = &g_k.ofiles[i];
            of->in_use = 1;
            of->flags = flags;
            of->offset = 0;
            of->refcnt = 1;
            of->inode = in;
            return of;
        }
    }
    return NULL;
}

int vfs_v2_alloc_fd(vfs_file_t *of) {
    for (int fd = 0; fd < (int)VFS_MAX_FDS; fd++) {
        if (g_k.fd_tab[fd] < 0) {
            g_k.fd_tab[fd] = (int)(of - g_k.ofiles);
            return fd;
        }
    }
    return -LAOS_EMFILE;
}

vfs_file_t *vfs_v2_get_file(int fd) {
    if (fd < 0 || fd >= (int)VFS_MAX_FDS) return NULL;
    int idx = g_k.fd_tab[fd];
    if (idx < 0 || idx >= (int)VFS_MAX_OPEN_FILES) return NULL;
    return g_k.ofiles[idx].in_use ? &g_k.ofiles[idx] : NULL;
}

void vfs_v2_init(void) {
    memset(&g_k, 0, sizeof(g_k));
    g_k.cur_pid = 1;
    for (size_t i = 0; i < VFS_MAX_FDS; i++) g_k.fd_tab[i] = -1;

    /* Mount root hierarchy */
    vfs_v2_register_node("/",      VFS_DIR, 0, 0755, NULL, NULL);
    vfs_v2_register_node("/proc",  VFS_DIR, 0, 0555, NULL, NULL);
    vfs_v2_register_node("/dev",   VFS_DIR, 0, 0755, NULL, NULL);
    vfs_v2_register_node("/etc",   VFS_DIR, 0, 0755, NULL, NULL);
    vfs_v2_register_node("/tmp",   VFS_DIR, 0, 0777, NULL, NULL);

    /* Register character device drivers (devfs) */
    vfs_v2_register_node("/dev/null",    VFS_CHAR, 0, 0666, &g_dev_null_ops, NULL);
    vfs_v2_register_node("/dev/zero",    VFS_CHAR, 0, 0666, &g_dev_zero_ops, NULL);
    vfs_v2_register_node("/dev/console", VFS_CHAR, 0, 0620, &g_console_ops,  NULL);
    vfs_v2_register_node("/dev/sx1278",  VFS_CHAR, 0, 0660, &g_rf_ops,       NULL);

    /* Register dynamic procfs entries */
    vfs_v2_register_node("/proc/version", VFS_PROC, 0, 0444, &g_proc_ops, (void *)(uintptr_t)proc_gen_version);
    vfs_v2_register_node("/proc/self",    VFS_PROC, 0, 0444, &g_proc_ops, (void *)(uintptr_t)proc_gen_id);

    /* Protected /etc file */
    vfs_v2_register_node("/etc/shadow", VFS_REG, 0, 0600, &g_tmpfs_ops, NULL);

    /* Bind POSIX stdin(0), stdout(1), stderr(2) to /dev/console */
    vfs_inode_t *con = NULL;
    for (size_t i = 0; i < VFS_MAX_INODES; i++) {
        if (strcmp(g_k.inodes[i].path, "/dev/console") == 0) { con = &g_k.inodes[i]; break; }
    }
    if (con) {
        for (int fd = 0; fd <= 2; fd++) {
            vfs_file_t *of = alloc_open_file(con, LAOS_O_RDWR);
            if (of) g_k.fd_tab[fd] = (int)(of - g_k.ofiles);
        }
    }
}
