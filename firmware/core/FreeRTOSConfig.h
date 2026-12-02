/*
 * FreeRTOS configuration for ikarosu (archived-docs/20261202/spec/tasks.md, "RTOS configuration"). Option names are
 * FreeRTOS's own interface. Port: FreeRTOS-Kernel portable/GCC/ARM_CM0 (upstream, unmodified).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#include <stdint.h>

extern volatile uint32_t platform_core_clock_hz;
__attribute__((noreturn)) void platform_reset_why(uint8_t why); /* platform.h */

/* Scheduling */
#define configUSE_PREEMPTION                    1
#define configUSE_TIME_SLICING                  0   /* the scan task must not be round-robined mid-scan */
#define configMAX_PRIORITIES                    4   /* idle 0, tasks 2, scan 3 around each scan */
#define configIDLE_SHOULD_YIELD                 1
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 0
#define configNUMBER_OF_CORES                   1

/* Tick: 1 kHz from SysTick on the processor clock (platform.md "SysTick": SYST_CSR.CLKSOURCE = 1). The clock
 * value is read when the scheduler starts and whenever vPortSetupTimerInterrupt() runs again (the hybrid
 * module's core-clock switch and STOP exit call it, hybrid.md 3 and 9.4).
 *
 * configSYSTICK_CLOCK_HZ must stay undefined. Defining it, even as configCPU_CLOCK_HZ, makes the ARM_CM0 port
 * clear CLKSOURCE, and on the STM32L0 SysTick's other clock is HCLK / 8 (RM0376 clock tree): every tick then
 * lasts 8 ms at either core clock (found on hardware, QUESTIONS.md). core/rtos_hooks.c refuses to build with it. */
#define configCPU_CLOCK_HZ                      (platform_core_clock_hz)
#define configTICK_RATE_HZ                      1000
#define configTICK_TYPE_WIDTH_IN_BITS           TICK_TYPE_WIDTH_32_BITS

/* Tickless idle: sleep (WFI, not STOP) when all tasks block for >= 2 ticks. */
#define configUSE_TICKLESS_IDLE                 1
#define configEXPECTED_IDLE_TIME_BEFORE_SLEEP   2

/* Memory: static only, no heap (no heap_x.c is linked). */
#define configSUPPORT_STATIC_ALLOCATION         1
#define configSUPPORT_DYNAMIC_ALLOCATION        0
#define configKERNEL_PROVIDED_STATIC_MEMORY     1   /* idle task TCB + stack (configMINIMAL_STACK_SIZE) */
#define configMINIMAL_STACK_SIZE                80  /* words: the idle task's stack, 320 B */
#define configSTACK_DEPTH_TYPE                  uint16_t
#define configMAX_TASK_NAME_LEN                 8

/* Features */
#define configUSE_TIMERS                        0
#define configUSE_MUTEXES                       0
#define configUSE_RECURSIVE_MUTEXES             0
#define configUSE_COUNTING_SEMAPHORES           0
#define configUSE_QUEUE_SETS                    0
#define configUSE_EVENT_GROUPS                  0
#define configUSE_STREAM_BUFFERS                0
#define configUSE_CO_ROUTINES                   0
#define configUSE_TASK_NOTIFICATIONS            1   /* the wake mechanism everywhere */
#define configTASK_NOTIFICATION_ARRAY_ENTRIES   1
#define configQUEUE_REGISTRY_SIZE               0
#define configUSE_TRACE_FACILITY                0
#define configGENERATE_RUN_TIME_STATS           0
#define configUSE_NEWLIB_REENTRANT              0
#define configUSE_APPLICATION_TASK_TAG          0
#define configUSE_MINI_LIST_ITEM                1
#define configENABLE_BACKWARD_COMPATIBILITY     0

/* Hooks */
#define configUSE_IDLE_HOOK                     1   /* WFI */
#define configUSE_TICK_HOOK                     0
#define configUSE_MALLOC_FAILED_HOOK            0   /* no heap (static allocation only): never called */
#define configCHECK_FOR_STACK_OVERFLOW          2   /* pattern check at every switch; hook resets */
#define configUSE_DAEMON_TASK_STARTUP_HOOK      0

/* Cortex-M0+ port */
#define configENABLE_MPU                        0
#define configCHECK_HANDLER_INSTALLATION        0   /* SVC/PendSV are installed directly in our vector table: no check needed */

/* API included */
#define INCLUDE_vTaskPrioritySet                1   /* the scan task changes its own priority */
#define INCLUDE_uxTaskPriorityGet               0   /* unused */
#define INCLUDE_vTaskDelete                     0
#define INCLUDE_vTaskSuspend                    1   /* portMAX_DELAY blocks forever */
#define INCLUDE_vTaskDelay                      1
#define INCLUDE_vTaskDelayUntil                 0   /* unused */
#define INCLUDE_xTaskGetSchedulerState          1   /* kept: enables queue.c's "no blocking while suspended" asserts */
#define INCLUDE_xTaskGetCurrentTaskHandle       1
#define INCLUDE_uxTaskGetStackHighWaterMark     1   /* tasks.md open question 1: measure on hardware */
#define INCLUDE_xTaskGetIdleTaskHandle          1   /* 0xF0 sub 0x07 */
#define INCLUDE_eTaskGetState                   0
#define INCLUDE_xTaskAbortDelay                 0
#define INCLUDE_xTaskGetHandle                  0
#define INCLUDE_xTaskResumeFromISR              0

/* RTOS assert: system reset (deliberate difference from the reference, which hung). */
#define configASSERT(x) do { if (!(x)) { platform_reset_why(8u /* PLATFORM_RESET_ASSERT */); } } while (0)

#endif /* FREERTOS_CONFIG_H */
