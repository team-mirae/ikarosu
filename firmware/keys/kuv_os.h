/*
 * The few RTOS services the keys, USB and Vial modules use from code that is also compiled on the host for the
 * tests (KUV_HOST): interrupt-masking critical sections, scheduler suspension, the tick in ms. On the host the
 * test harness provides kuv_host_now() and the locks are no-ops (single-threaded).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef KUV_OS_H
#define KUV_OS_H

#include <stdint.h>

#ifdef KUV_HOST
uint32_t kuv_host_now(void);
#define KUV_CRITICAL_ENTER() ((void)0)
#define KUV_CRITICAL_EXIT()  ((void)0)
#define KUV_SUSPEND_ALL()    ((void)0)
#define KUV_RESUME_ALL()     ((void)0)
static inline uint32_t kuv_now(void) { return kuv_host_now(); }
#else
#include "FreeRTOS.h"
#include "task.h"
#define KUV_CRITICAL_ENTER() taskENTER_CRITICAL()
#define KUV_CRITICAL_EXIT()  taskEXIT_CRITICAL()
#define KUV_SUSPEND_ALL()    vTaskSuspendAll()
#define KUV_RESUME_ALL()     ((void)xTaskResumeAll())
/* 1 tick = 1 ms (configTICK_RATE_HZ 1000) */
static inline uint32_t kuv_now(void) { return (uint32_t)xTaskGetTickCount(); }
#endif

#endif /* KUV_OS_H */
