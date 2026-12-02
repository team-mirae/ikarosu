/*
 * FreeRTOS application hooks (archived-docs/20261202/spec/tasks.md, RTOS configuration).
 *
 * SPDX-License-Identifier: MIT
 */
#include "FreeRTOS.h"
#include "task.h"
#include "cm0plus.h"
#include "platform.h"

/* SysTick must count the processor clock (platform.md "SysTick"). With configSYSTICK_CLOCK_HZ defined the port
 * selects the external SysTick clock, HCLK / 8 on the STM32L0, and the RTOS tick runs 8 times slow. */
#ifdef configSYSTICK_CLOCK_HZ
#error "configSYSTICK_CLOCK_HZ must not be defined: SysTick has to run from the processor clock"
#endif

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
