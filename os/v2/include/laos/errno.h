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

#ifndef LAOS_ERRNO_H
#define LAOS_ERRNO_H

/* POSIX.1-2017 compatible error codes (returned negated by kernel syscalls) */
#define LAOS_OK       0
#define LAOS_EPERM    1
#define LAOS_ENOENT   2
#define LAOS_ESRCH    3
#define LAOS_EIO      5
#define LAOS_EBADF    9
#define LAOS_ENOMEM   12
#define LAOS_EACCES   13
#define LAOS_EEXIST   17
#define LAOS_ENOTDIR  20
#define LAOS_EISDIR   21
#define LAOS_EINVAL   22
#define LAOS_EMFILE   24
#define LAOS_ENOSPC   28
#define LAOS_EPIPE    32
#define LAOS_ENOSYS   38

const char *laos_strerror(int err);

#endif /* LAOS_ERRNO_H */
