/*
 * Platform init in archived-docs/20261202/spec/platform.md order, the pre-scheduler delay, and the flash-resident reset.
 *
 * SPDX-License-Identifier: MIT
 */
#include "platform.h"
#include "cm0plus.h"
#include "gpio.h"
#include "stm32l072_regs.h"
#include "timing.h"

extern const char ikarosu_identity[];

void platform_delay_us_at(uint32_t hz, uint32_t us)
{
    uint32_t want = cycles_for_us(hz, us);
    SYSTICK->CSR = 0u;
    SYSTICK->RVR = SYST_RVR_MAX;
    SYSTICK->CVR = 0u;
    SYSTICK->CSR = SYST_CSR_CLKSOURCE | SYST_CSR_ENABLE;
    uint32_t last = SYSTICK->CVR, done = 0u;
    while (done < want) {
        uint32_t now = SYSTICK->CVR;
        done += (last - now) & SYST_RVR_MAX; /* down-counter; one wrap per poll at most */
        last = now;
#ifdef PLATFORM_HOST_MODEL
        host_model_step();
#endif
    }
    SYSTICK->CSR = 0u;
    SCB->ICSR = SCB_ICSR_PENDSTCLR;
}

__attribute__((weak)) void platform_hook_pre_reset(uint8_t why) { (void)why; }

void platform_reset_why(uint8_t why)
{
    cpu_irq_disable();
    platform_hook_pre_reset(why);
    cpu_system_reset();
}

void platform_reset(void) { platform_reset_why(PLATFORM_RESET_OTHER); }

__attribute__((weak)) void platform_matrix_hw_init(void) {}

/* PD2 high without a glitch (platform.md step 3): clock on and read back, level first, then push-pull,
 * no pull, output mode. */
static void pd2_high(void)
{
    RCC->IOPENR |= RCC_IOPENR_GPIODEN;
    (void)RCC->IOPENR;
    gpio_high(PD2_PORT, PD2_PIN);
    gpio_set_otype(PD2_PORT, PD2_PIN, GPIO_OTYPE_PUSHPULL);
    gpio_set_pull(PD2_PORT, PD2_PIN, GPIO_PULL_NONE);
    gpio_set_mode(PD2_PORT, PD2_PIN, GPIO_MODE_OUTPUT);
}

/* Bank 1 may hand over with SysTick running and IRQs enabled or pending in the NVIC (platform.md open
 * question 5). Interrupts are masked from the reset handler on; before anything can unmask them, nothing of
 * Bank 1's interrupt state may remain. Each module enables its own IRQs later (nvic_setup). */
static void clear_bank1_interrupts(void)
{
    SYSTICK->CSR = 0u;
    NVIC_ICER = 0xFFFFFFFFu;
    NVIC_ICPR = 0xFFFFFFFFu;
    SCB->ICSR = SCB_ICSR_PENDSTCLR | SCB_ICSR_PENDSVCLR;
}

/* PA3-PA7 (SW1-SW5) inputs with pull-ups, once, before any read (dip.md, PFU reply). PC4 is set by SW6. */
static void dip_pins_init(void)
{
    for (unsigned pin = DIP_SW1_PIN; pin <= DIP_SW5_PIN; pin++) {
        gpio_input_init(GPIOA, pin, GPIO_PULL_UP);
    }
}

/* Every priority written before any IRQ is enabled (tasks.md, Interrupts; platform.md, Timing). */
static void irq_priorities_init(void)
{
    nvic_set_priority(IRQ_USB, IRQ_PRIO_USB);
    nvic_set_priority(IRQ_TIM2, IRQ_PRIO_TIM2);
    nvic_set_priority(IRQ_SPI1, IRQ_PRIO_SPI1);
    nvic_set_priority(IRQ_EXTI4_15, IRQ_PRIO_EXTI4_15);
    nvic_set_priority(IRQ_LPTIM1, IRQ_PRIO_LPTIM1);
}

void platform_init(void)
{
    /* 1. Keep the identity string referenced (it is also KEEP in the linker script). */
    (void)*(const volatile char *)ikarosu_identity;

    /* 2. SW6, at whatever clock Bank 1 left. Doesn't return when SW6 is ON. */
    platform_sw6_check();

    /* 3. PD2 high. */
    pd2_high();

    clear_bank1_interrupts();

    /* 4. Clock tree. */
    platform_clock_init_usb_tree();

    dip_pins_init();
    irq_priorities_init();

    /* 5. Matrix hardware, settings record, calibration (ec-scan.md, calibration.md, eeprom.md). */
    platform_matrix_hw_init();
}
