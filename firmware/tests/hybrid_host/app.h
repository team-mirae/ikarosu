/*
 * Host stand-in for core/app.h when hybrid/hybrid_task.c is compiled into tests/host_hybrid_test.c: the few
 * FreeRTOS calls the hybrid task code makes, backed by the test's simulated clock (it advances time and lets the
 * simulated radio run).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef APP_H
#define APP_H

#include <stdbool.h>
#include <stdint.h>

typedef uint32_t TickType_t;
typedef long BaseType_t;
typedef void *TaskHandle_t;
#define pdTRUE  1
#define pdFALSE 0

extern TaskHandle_t scan_task_handle;

TickType_t xTaskGetTickCount(void);
void vTaskDelay(TickType_t ticks);
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks);
BaseType_t xTaskNotifyGive(TaskHandle_t task);
void host_critical_enter(void);
void host_critical_exit(void);
#define taskENTER_CRITICAL() host_critical_enter()
#define taskEXIT_CRITICAL()  host_critical_exit()

#endif /* APP_H */
