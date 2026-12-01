/*
 * Host stand-in for core/app.h when hybrid/hybrid_hw.c is compiled into tests/host_tick_test.c: the FreeRTOS calls
 * hybrid_hw.c makes, backed by the test's tick counter (which the SysTick model advances through the real port's
 * tick setup).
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
TickType_t xTaskGetTickCountFromISR(void);
void vTaskNotifyGiveFromISR(TaskHandle_t task, BaseType_t *woken);
#define portYIELD_FROM_ISR(x) ((void)(x))

#endif /* APP_H */
