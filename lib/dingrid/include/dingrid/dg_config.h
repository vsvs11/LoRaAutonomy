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

#ifndef DINGRID_CONFIG_H
#define DINGRID_CONFIG_H

/*
 * DinGrid modular feature flags.
 * Override any flag via -D... at compile time to strip or enable subsystems
 * cleanly for bare-metal MCUs, RTOSes (FreeRTOS/Zephyr), or POSIX/Linux.
 */
#ifndef DG_ENABLE_KALMAN
#define DG_ENABLE_KALMAN     1
#endif

#ifndef DG_ENABLE_CHANNEL
#define DG_ENABLE_CHANNEL    1
#endif

#ifndef DG_ENABLE_POLICY
#define DG_ENABLE_POLICY     1
#endif

#ifndef DG_ENABLE_SCHEDULER
#define DG_ENABLE_SCHEDULER  1
#endif

#ifndef DG_ENABLE_TSCH
#define DG_ENABLE_TSCH       1
#endif

#ifndef DG_ENABLE_HORIZON
#define DG_ENABLE_HORIZON    1
#endif

#ifndef DG_ENABLE_FRAME
#define DG_ENABLE_FRAME      1
#endif

#ifndef DG_ENABLE_ARQ
#define DG_ENABLE_ARQ        1
#endif

#ifndef DG_ENABLE_LOG
#define DG_ENABLE_LOG        1
#endif

#ifndef DG_ENABLE_CRYPTO
#define DG_ENABLE_CRYPTO     1
#endif

#ifndef DG_ENABLE_COMPRESS
#define DG_ENABLE_COMPRESS   1
#endif

/* Safe static bounds */
#ifndef DG_MAX_NODES
#define DG_MAX_NODES         32U
#endif

#ifndef DG_MAX_CHANNELS
#define DG_MAX_CHANNELS      8U
#endif

#endif /* DINGRID_CONFIG_H */
