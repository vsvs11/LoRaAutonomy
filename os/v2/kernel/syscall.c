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

#include "laos/syscall.h"
#include "laos/vfs.h"
#include "laos/errno.h"
#include <stdio.h>
#include <string.h>

extern const vfs_file_ops_t g_tmpfs_ops;
extern const vfs_file_ops_t g_pipe_ops;

static vfs_inode_t *find_inode(const char *path) {
    if (!path) return NULL;
    for (size_t i = 0; i < VFS_MAX_INODES; i++) {
        if (g_k.inodes[i].type != VFS_FREE && strcmp(g_k.inodes[i].path, path) == 0) {
            return &g_k.inodes[i];
        }
    }
    return NULL;
}

static vfs_file_t *alloc_ofile(vfs_inode_t *in, uint16_t flags) {
    for (size_t i = 0; i < VFS_MAX_OPEN_FILES; i++) {
        if (!g_k.ofiles[i].in_use) {
            g_k.ofiles[i].in_use = 1;
            g_k.ofiles[i].flags = flags;
            g_k.ofiles[i].offset = 0;
            g_k.ofiles[i].refcnt = 1;
            g_k.ofiles[i].inode = in;
            return &g_k.ofiles[i];
        }
    }
    return NULL;
}

static intptr_t sys_read(intptr_t fd, intptr_t buf, intptr_t count) {
    vfs_file_t *f = vfs_v2_get_file((int)fd);
    if (!f || !buf) return -LAOS_EBADF;
    if (!f->inode->ops || !f->inode->ops->read) return -LAOS_EINVAL;
    if (!(f->flags & LAOS_O_RDONLY)) return -LAOS_EBADF;
    return f->inode->ops->read(f, (void *)buf, (size_t)count);
}

static intptr_t sys_write(intptr_t fd, intptr_t buf, intptr_t count) {
    vfs_file_t *f = vfs_v2_get_file((int)fd);
    if (!f || !buf) return -LAOS_EBADF;
    if (!f->inode->ops || !f->inode->ops->write) return -LAOS_EINVAL;
    if (!(f->flags & LAOS_O_WRONLY)) return -LAOS_EBADF;
    return f->inode->ops->write(f, (const void *)buf, (size_t)count);
}

static intptr_t sys_open(intptr_t path_p, intptr_t flags_p, intptr_t mode_p) {
    const char *path = (const char *)path_p;
    uint16_t flags = (uint16_t)flags_p;
    uint16_t mode = (uint16_t)(mode_p ? mode_p : 0644);
    if (!path || path[0] != '/') return -LAOS_EINVAL;

    vfs_inode_t *in = find_inode(path);
    if (!in) {
        if (!(flags & LAOS_O_CREAT)) return -LAOS_ENOENT;
        if (g_k.cur_uid != 0 && strncmp(path, "/tmp/", 5) != 0) return -LAOS_EACCES;
        int rc = vfs_v2_register_node(path, VFS_REG, g_k.cur_uid, mode, &g_tmpfs_ops, NULL);
        if (rc != 0) return rc;
        in = find_inode(path);
    }
    if (in->type == VFS_DIR) return -LAOS_EISDIR;
    if ((flags & LAOS_O_RDONLY) && !vfs_v2_perm_ok(in, g_k.cur_uid, 4U)) return -LAOS_EACCES;
    if ((flags & LAOS_O_WRONLY) && !vfs_v2_perm_ok(in, g_k.cur_uid, 2U)) return -LAOS_EACCES;
    if ((flags & LAOS_O_TRUNC) && in->type == VFS_REG) in->size = 0;

    vfs_file_t *of = alloc_ofile(in, flags);
    if (!of) return -LAOS_ENOMEM;
    int fd = vfs_v2_alloc_fd(of);
    if (fd < 0) { of->in_use = 0; return fd; }
    return fd;
}

static intptr_t sys_close(intptr_t fd_p, intptr_t a1, intptr_t a2) {
    (void)a1; (void)a2;
    int fd = (int)fd_p;
    vfs_file_t *f = vfs_v2_get_file(fd);
    if (!f) return -LAOS_EBADF;
    g_k.fd_tab[fd] = -1;
    if (--f->refcnt == 0) {
        if (f->inode->ops && f->inode->ops->close) f->inode->ops->close(f);
        f->in_use = 0;
    }
    return LAOS_OK;
}

static intptr_t sys_stat(intptr_t path_p, intptr_t st_p, intptr_t a2) {
    (void)a2;
    vfs_inode_t *in = find_inode((const char *)path_p);
    laos_stat_t *st = (laos_stat_t *)st_p;
    if (!in) return -LAOS_ENOENT;
    if (!st) return -LAOS_EINVAL;
    st->mode = in->mode;
    st->uid = in->uid;
    st->gid = in->gid;
    st->size = in->size;
    st->type = (uint8_t)in->type;
    return LAOS_OK;
}

static intptr_t sys_pipe(intptr_t fds_p, intptr_t a1, intptr_t a2) {
    (void)a1; (void)a2;
    int *fds = (int *)fds_p;
    if (!fds) return -LAOS_EINVAL;
    vfs_pipe_t *p = NULL;
    for (size_t i = 0; i < VFS_MAX_PIPES; i++) {
        if (!g_k.pipes[i].in_use) { p = &g_k.pipes[i]; break; }
    }
    if (!p) return -LAOS_ENOMEM;
    memset(p, 0, sizeof(*p));
    p->in_use = 1;
    p->inode.type = VFS_PIPE;
    p->inode.ops = &g_pipe_ops;
    p->inode.priv = p;

    vfs_file_t *rf = alloc_ofile(&p->inode, LAOS_O_RDONLY);
    vfs_file_t *wf = alloc_ofile(&p->inode, LAOS_O_WRONLY);
    if (!rf || !wf) {
        if (rf) rf->in_use = 0;
        if (wf) wf->in_use = 0;
        p->in_use = 0;
        return -LAOS_ENOMEM;
    }
    int rfd = vfs_v2_alloc_fd(rf);
    int wfd = vfs_v2_alloc_fd(wf);
    if (rfd < 0 || wfd < 0) {
        if (rfd >= 0) g_k.fd_tab[rfd] = -1;
        if (wfd >= 0) g_k.fd_tab[wfd] = -1;
        rf->in_use = 0; wf->in_use = 0; p->in_use = 0;
        return -LAOS_EMFILE;
    }
    fds[0] = rfd;
    fds[1] = wfd;
    return LAOS_OK;
}

static intptr_t sys_dup2(intptr_t oldfd_p, intptr_t newfd_p, intptr_t a2) {
    (void)a2;
    int oldfd = (int)oldfd_p, newfd = (int)newfd_p;
    if (newfd < 0 || newfd >= (int)VFS_MAX_FDS) return -LAOS_EBADF;
    vfs_file_t *of = vfs_v2_get_file(oldfd);
    if (!of) return -LAOS_EBADF;
    if (oldfd == newfd) return newfd;
    if (g_k.fd_tab[newfd] >= 0) sys_close(newfd, 0, 0);
    g_k.fd_tab[newfd] = (int)(of - g_k.ofiles);
    of->refcnt++;
    return newfd;
}

static intptr_t sys_unlink(intptr_t path_p, intptr_t a1, intptr_t a2) {
    (void)a1; (void)a2;
    vfs_inode_t *in = find_inode((const char *)path_p);
    if (!in) return -LAOS_ENOENT;
    if (in->type == VFS_DIR) return -LAOS_EISDIR;
    if (!vfs_v2_perm_ok(in, g_k.cur_uid, 2U)) return -LAOS_EACCES;
    in->type = VFS_FREE;
    return LAOS_OK;
}

static intptr_t sys_mkdir(intptr_t path_p, intptr_t mode_p, intptr_t a2) {
    (void)a2;
    const char *path = (const char *)path_p;
    if (g_k.cur_uid != 0 && (!path || strncmp(path, "/tmp/", 5) != 0)) return -LAOS_EACCES;
    return vfs_v2_register_node(path, VFS_DIR, g_k.cur_uid, (uint16_t)(mode_p ? mode_p : 0755), NULL, NULL);
}

static intptr_t sys_chmod(intptr_t path_p, intptr_t mode_p, intptr_t a2) {
    (void)a2;
    vfs_inode_t *in = find_inode((const char *)path_p);
    if (!in) return -LAOS_ENOENT;
    if (g_k.cur_uid != 0 && g_k.cur_uid != in->uid) return -LAOS_EPERM;
    in->mode = (uint16_t)(mode_p & 0777U);
    return LAOS_OK;
}

static intptr_t sys_getpid(intptr_t a0, intptr_t a1, intptr_t a2) { (void)a0; (void)a1; (void)a2; return g_k.cur_pid; }
static intptr_t sys_getuid(intptr_t a0, intptr_t a1, intptr_t a2) { (void)a0; (void)a1; (void)a2; return g_k.cur_uid; }

static intptr_t sys_setuid(intptr_t uid_p, intptr_t a1, intptr_t a2) {
    (void)a1; (void)a2;
    uint16_t uid = (uint16_t)uid_p;
    if (g_k.cur_uid != 0 && uid != g_k.cur_uid) return -LAOS_EPERM;
    g_k.cur_uid = uid;
    g_k.cur_gid = uid;
    g_k.cur_ring = (uid == 0) ? 0 : (uid < 1000 ? 1 : 3);
    return LAOS_OK;
}

static intptr_t sys_ioctl(intptr_t fd_p, intptr_t req_p, intptr_t arg_p) {
    vfs_file_t *f = vfs_v2_get_file((int)fd_p);
    if (!f) return -LAOS_EBADF;
    if (!f->inode->ops || !f->inode->ops->ioctl) return -LAOS_ENOSYS;
    return f->inode->ops->ioctl(f, (uint32_t)req_p, (void *)arg_p);
}

static intptr_t sys_uname(intptr_t buf_p, intptr_t cap_p, intptr_t a2) {
    (void)a2;
    char *buf = (char *)buf_p;
    size_t cap = (size_t)cap_p;
    if (!buf || cap < 16U) return -LAOS_EINVAL;
    const char *s = "LAOS 2.0.0 POSIX-syscall-vtable zero-heap\n";
    size_t n = strlen(s);
    if (n >= cap) n = cap - 1U;
    memcpy(buf, s, n);
    buf[n] = '\0';
    return (intptr_t)n;
}

static intptr_t sys_getdents(intptr_t out_p, intptr_t max_p, intptr_t prefix_p) {
    laos_dirent_t *out = (laos_dirent_t *)out_p;
    size_t max_n = (size_t)max_p;
    const char *prefix = (const char *)prefix_p;
    if (!out || max_n == 0) return -LAOS_EINVAL;
    size_t plen = (prefix && prefix[0] && strcmp(prefix, "/") != 0) ? strlen(prefix) : 0;
    size_t cnt = 0;
    for (size_t i = 0; i < VFS_MAX_INODES && cnt < max_n; i++) {
        const vfs_inode_t *in = &g_k.inodes[i];
        if (in->type == VFS_FREE) continue;
        if (plen > 0 && strncmp(in->path, prefix, plen) != 0) continue;
        out[cnt].type = (uint16_t)in->type;
        out[cnt].mode = in->mode;
        out[cnt].uid  = in->uid;
        out[cnt].size = in->size;
        snprintf(out[cnt].name, sizeof(out[cnt].name), "%s", in->path);
        cnt++;
    }
    return (intptr_t)cnt;
}

static intptr_t sys_lseek(intptr_t fd_p, intptr_t off_p, intptr_t whence_p) {
    vfs_file_t *f = vfs_v2_get_file((int)fd_p);
    if (!f) return -LAOS_EBADF;
    int64_t base = 0;
    if (whence_p == LAOS_SEEK_SET) base = 0;
    else if (whence_p == LAOS_SEEK_CUR) base = (int64_t)f->offset;
    else if (whence_p == LAOS_SEEK_END) base = (int64_t)f->inode->size;
    else return -LAOS_EINVAL;
    int64_t next = base + (int64_t)off_p;
    if (next < 0) return -LAOS_EINVAL;
    f->offset = (uint32_t)next;
    return (intptr_t)f->offset;
}

/* Single authoritative syscall vector table (ZERO else-if dispatch!) */
static const laos_sys_fn_t g_syscalls[SYS_COUNT] = {
    [SYS_READ]     = sys_read,
    [SYS_WRITE]    = sys_write,
    [SYS_OPEN]     = sys_open,
    [SYS_CLOSE]    = sys_close,
    [SYS_STAT]     = sys_stat,
    [SYS_PIPE]     = sys_pipe,
    [SYS_DUP2]     = sys_dup2,
    [SYS_UNLINK]   = sys_unlink,
    [SYS_MKDIR]    = sys_mkdir,
    [SYS_CHMOD]    = sys_chmod,
    [SYS_GETPID]   = sys_getpid,
    [SYS_GETUID]   = sys_getuid,
    [SYS_SETUID]   = sys_setuid,
    [SYS_IOCTL]    = sys_ioctl,
    [SYS_UNAME]    = sys_uname,
    [SYS_GETDENTS] = sys_getdents,
    [SYS_LSEEK]    = sys_lseek,
};

intptr_t laos_syscall(int nr, intptr_t a0, intptr_t a1, intptr_t a2) {
    if (nr < 0 || nr >= (int)SYS_COUNT || !g_syscalls[nr]) {
        g_k.last_errno = LAOS_ENOSYS;
        return -LAOS_ENOSYS;
    }
    intptr_t res = g_syscalls[nr](a0, a1, a2);
    g_k.last_errno = (res < 0) ? (int)(-res) : LAOS_OK;
    return res;
}

int laos_errno_get(void) {
    return g_k.last_errno;
}
