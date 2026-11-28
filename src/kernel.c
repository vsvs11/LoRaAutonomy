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

#include "kernel.h"
#include "config.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "kernel";

typedef struct {
    bool         used;
    TaskHandle_t handle;
    subsys_id_t  subsys_id;
    UBaseType_t  priority;
    uint32_t     stack_bytes;
    char         name[configMAX_TASK_NAME_LEN];
} kernel_task_entry_t;

static kernel_task_entry_t s_tasks[TASKS_MAX];
static SemaphoreHandle_t   s_kernel_mutex = NULL;

kernel_err_t kernel_init(void) {
    if (s_kernel_mutex == NULL) {
        memset(s_tasks, 0, sizeof(s_tasks));
        s_kernel_mutex = xSemaphoreCreateMutex();
        if (s_kernel_mutex == NULL) {
            return KERNEL_STATUS_NO_MEM;
        }
    }
    return KERNEL_STATUS_OK;
}

kernel_err_t create_task(const char *name, TaskFunction_t func, void *arg,
                         uint32_t stack_bytes, UBaseType_t priority,
                         TaskHandle_t *out_handle, subsys_id_t subsys_id) {
    if (func == NULL || name == NULL) {
        return KERNEL_STATUS_INVALID;
    }
    if (stack_bytes < 1024 || stack_bytes > 16384) {
        return KERNEL_STATUS_INVALID;
    }
    if (priority >= configMAX_PRIORITIES || (int)subsys_id >= SUBSYS_COUNT) {
        return KERNEL_STATUS_INVALID;
    }
    if (s_kernel_mutex == NULL && kernel_init() != KERNEL_STATUS_OK) {
        return KERNEL_STATUS_NO_MEM;
    }

    xSemaphoreTake(s_kernel_mutex, portMAX_DELAY);

    int slot = -1;
    for (int i = 0; i < TASKS_MAX; i++) {
        if (!s_tasks[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        xSemaphoreGive(s_kernel_mutex);
        ESP_LOGE(TAG, "Task registry full (max=%d)", TASKS_MAX);
        return KERNEL_STATUS_FULL;
    }

    TaskHandle_t created_handle = NULL;
    BaseType_t res = xTaskCreate(
        func,
        name,
        stack_bytes,
        arg,
        priority,
        &created_handle
    );
    if (res != pdPASS || created_handle == NULL) {
        xSemaphoreGive(s_kernel_mutex);
        ESP_LOGE(TAG, "Failed to allocate task '%s'", name);
        return KERNEL_STATUS_NO_MEM;
    }

    s_tasks[slot].used        = true;
    s_tasks[slot].handle      = created_handle;
    s_tasks[slot].subsys_id   = subsys_id;
    s_tasks[slot].priority    = priority;
    s_tasks[slot].stack_bytes = stack_bytes;
    strncpy(s_tasks[slot].name, name, sizeof(s_tasks[slot].name) - 1);
    s_tasks[slot].name[sizeof(s_tasks[slot].name) - 1] = '\0';

    xSemaphoreGive(s_kernel_mutex);

    if (out_handle != NULL) {
        *out_handle = created_handle;
    }
    ESP_LOGI(TAG, "Task '%s' started (subsys=%d, prio=%u, stack=%lu)",
             name, (int)subsys_id, (unsigned)priority, (unsigned long)stack_bytes);
    return KERNEL_STATUS_OK;
}

kernel_err_t kill_task(TaskHandle_t handle) {
    if (handle == NULL) {
        return KERNEL_STATUS_INVALID;
    }

    if (s_kernel_mutex != NULL) {
        xSemaphoreTake(s_kernel_mutex, portMAX_DELAY);
        for (int i = 0; i < TASKS_MAX; i++) {
            if (s_tasks[i].used && s_tasks[i].handle == handle) {
                s_tasks[i].used   = false;
                s_tasks[i].handle = NULL;
                break;
            }
        }
        xSemaphoreGive(s_kernel_mutex);
    }

    vTaskDelete(handle);
    return KERNEL_STATUS_OK;
}

kernel_err_t kill_subsystem(subsys_id_t subsys_id) {
    if ((int)subsys_id >= SUBSYS_COUNT || s_kernel_mutex == NULL) {
        return KERNEL_STATUS_INVALID;
    }

    TaskHandle_t to_kill[TASKS_MAX];
    int kill_count = 0;

    xSemaphoreTake(s_kernel_mutex, portMAX_DELAY);
    for (int i = 0; i < TASKS_MAX; i++) {
        if (s_tasks[i].used && s_tasks[i].subsys_id == subsys_id) {
            to_kill[kill_count++] = s_tasks[i].handle;
            s_tasks[i].used       = false;
            s_tasks[i].handle     = NULL;
        }
    }
    xSemaphoreGive(s_kernel_mutex);

    TaskHandle_t self = xTaskGetCurrentTaskHandle();
    bool kill_self = false;
    for (int i = 0; i < kill_count; i++) {
        if (to_kill[i] == self) {
            kill_self = true;
        } else {
            vTaskDelete(to_kill[i]);
        }
    }

    ESP_LOGW(TAG, "Terminated subsystem %d (%d tasks)", (int)subsys_id, kill_count);
    if (kill_self) {
        vTaskDelete(NULL);
    }
    return KERNEL_STATUS_OK;
}

kernel_err_t create_queue(UBaseType_t queue_len, UBaseType_t item_size,
                          QueueHandle_t *out_queue) {
    if (out_queue == NULL || queue_len == 0 || item_size == 0) {
        return KERNEL_STATUS_INVALID;
    }

    QueueHandle_t q = xQueueCreate(queue_len, item_size);
    if (q == NULL) {
        ESP_LOGE(TAG, "Failed to allocate FreeRTOS queue");
        return KERNEL_STATUS_NO_MEM;
    }

    *out_queue = q;
    return KERNEL_STATUS_OK;
}

int kernel_get_tasks(kernel_task_info_t *out_list, int max_entries) {
    if (out_list == NULL || max_entries <= 0 || s_kernel_mutex == NULL) {
        return 0;
    }

    int count = 0;
    xSemaphoreTake(s_kernel_mutex, portMAX_DELAY);
    for (int i = 0; i < TASKS_MAX && count < max_entries; i++) {
        if (s_tasks[i].used && s_tasks[i].handle != NULL) {
            strncpy(out_list[count].name, s_tasks[i].name, sizeof(out_list[count].name) - 1);
            out_list[count].name[sizeof(out_list[count].name) - 1] = '\0';
            out_list[count].subsys_id       = s_tasks[i].subsys_id;
            out_list[count].priority        = s_tasks[i].priority;
            out_list[count].stack_bytes     = s_tasks[i].stack_bytes;
            out_list[count].stack_hwm_bytes = (uint32_t)uxTaskGetStackHighWaterMark(s_tasks[i].handle);
            count++;
        }
    }
    xSemaphoreGive(s_kernel_mutex);
    return count;
}
