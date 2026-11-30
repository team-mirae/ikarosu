/*
 * FreeRTOS application hooks (docs/spec/tasks.md, RTOS configuration).
 *
 * SPDX-License-Identifier: MIT
 */
#include "FreeRTOS.h"
#include "task.h"
#include "cm0plus.h"
#include "platform.h"

/* Idle: WFI once per pass (tickless idle handles the longer sleeps). */
void vApplicationIdleHook(void)
{
    cpu_wfi();
}

/* Stack overflow seen at a context switch: system reset (Bank 1, then us again). */
void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
    (void)task;
    (void)name;
    platform_reset();
}

/* Never called: there is no heap. Counts only. */
volatile uint32_t rtos_malloc_failed_count;
void vApplicationMallocFailedHook(void)
{
    rtos_malloc_failed_count++;
}
