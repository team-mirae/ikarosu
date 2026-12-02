/*
 * main: platform init, LEDs, tasks, scheduler (archived-docs/20261202/spec/tasks.md, "Startup order").
 *
 * SPDX-License-Identifier: MIT
 */
#include "app.h"
#include "gpio.h"
#include "platform.h"

int main(void)
{
    /* 1. Platform: SW6, PD2, clocks, DIP pins, IRQ priorities, matrix hardware (platform.md). */
    platform_init();

    /* 2. Both LEDs off. */
    led_init();

    /* 3-5. USB init, queues, tasks. 6. No early-init hooks in ikarosu. */
    app_create_tasks();

    /* 7. Start the scheduler (SysTick 1 kHz, idle task). It only returns on failure. */
    vTaskStartScheduler();
    platform_reset();
}
