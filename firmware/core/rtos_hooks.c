/*
 * FreeRTOS application hooks (archived-docs/20261202/spec/tasks.md, RTOS configuration).
 *
 * SPDX-License-Identifier: MIT
 */
#include "FreeRTOS.h"
#include "task.h"
#include "cm0plus.h"
#include "platform.h"
#include "app.h"
#include "pfu_diag.h"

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
    platform_reset_why(PLATFORM_RESET_STACK);
}

/* 0xF0 sub 0x07 (usb.md 7.5): the bytes of each stack never used since boot, little-endian u16 each: usb, key,
 * scan and idle task (FreeRTOS's high-water mark: the 0xA5 fill still intact), then the main stack. */
void rtos_stack_marks(uint8_t out[PFU_DIAG_STACKS_LEN])
{
    TaskHandle_t h[4] = {usb_task_handle, key_task_handle, scan_task_handle, xTaskGetIdleTaskHandle()};
    for (unsigned i = 0; i < 5u; i++) {
        uint32_t v = i < 4u ? (h[i] ? 4u * (uint32_t)uxTaskGetStackHighWaterMark(h[i]) : 0u)
                            : platform_main_stack_free();
        out[2u * i] = (uint8_t)v;
        out[2u * i + 1u] = (uint8_t)(v >> 8);
    }
}

/* Never called: there is no heap. Counts only. */
volatile uint32_t rtos_malloc_failed_count;
void vApplicationMallocFailedHook(void)
{
    rtos_malloc_failed_count++;
}
