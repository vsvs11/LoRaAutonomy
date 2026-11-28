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

#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "subsystems.h"
#include <stdint.h>
#include <stddef.h>

typedef enum {
    KERNEL_STATUS_OK       = 0,
    KERNEL_STATUS_INVALID  = -1,
    KERNEL_STATUS_NO_MEM   = -2,
    KERNEL_STATUS_FULL     = -3,
    KERNEL_STATUS_NOTFOUND = -4,
    KERNEL_STATUS_UNKNOWN  = -5
} kernel_err_t;

typedef struct {
    char        name[configMAX_TASK_NAME_LEN];
    subsys_id_t subsys_id;
    UBaseType_t priority;
    uint32_t    stack_bytes;
    uint32_t    stack_hwm_bytes;
} kernel_task_info_t;

kernel_err_t kernel_init(void);

kernel_err_t create_task(const char *name, TaskFunction_t func, void *arg,
                         uint32_t stack_bytes, UBaseType_t priority,
                         TaskHandle_t *out_handle, subsys_id_t subsys_id);

kernel_err_t kill_task(TaskHandle_t handle);
kernel_err_t kill_subsystem(subsys_id_t subsys_id);

kernel_err_t create_queue(UBaseType_t queue_len, UBaseType_t item_size,
                          QueueHandle_t *out_queue);

int kernel_get_tasks(kernel_task_info_t *out_list, int max_entries);
