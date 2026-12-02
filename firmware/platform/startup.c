/*
 * Vector table and reset sequence (archived-docs/20261202/spec/platform.md, "Reset sequence" and "Vector table").
 * Compiled without LTO (the vector table, the weak handler aliases and the copy loops stay as written).
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "cm0plus.h"
#include "platform.h"
#include "stm32l072_regs.h"

extern uint32_t _estack;   /* top of RAM, 0x20005000 */
extern uint32_t _sidata;   /* .data image in flash */
extern uint32_t _sdata, _edata, _sbss, _ebss;
extern uint32_t _enoinit;  /* end of .noinit: the main stack's lowest address */

int main(void);
void Reset_Handler(void);
void Default_Handler(void);
static void reset_c(void);

/* FreeRTOS's Cortex-M0 port (third_party/FreeRTOS-Kernel/portable/GCC/ARM_CM0). */
void SVC_Handler(void);
void PendSV_Handler(void);
void SysTick_Handler(void);

/* Module interrupt handlers. Until a module defines one, its vector points at Default_Handler (reset).
 * None of these IRQs is enabled before its module exists. */
void EXTI4_15_IRQHandler(void) __attribute__((weak, alias("Default_Handler"))); /* Hybrid wake (hybrid.md) */
void LPTIM1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));   /* STOP wake timer (hybrid.md) */
void TIM2_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));     /* scan clock (ec-scan.md) */
void SPI1_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));     /* radio link (hybrid.md) */
void USB_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));      /* TinyUSB (usb.md) */

typedef void (*vector_t)(void);

/* 48 words: 16 system + 32 IRQ. Reserved slots are 0; every other unused slot resets. */
__attribute__((section(".isr_vector"), used)) const vector_t vector_table[48] = {
    (vector_t)&_estack, /* 0: initial SP */
    Reset_Handler,      /* 1 */
    Default_Handler,    /* 2: NMI */
    Default_Handler,    /* 3: HardFault */
    0, 0, 0, 0, 0, 0, 0, /* 4-10 reserved */
    SVC_Handler,        /* 11 */
    0, 0,               /* 12-13 reserved */
    PendSV_Handler,     /* 14 */
    SysTick_Handler,    /* 15 */
    /* IRQ 0..31 (vector index 16 + n) */
    Default_Handler,     /* 0 WWDG */
    Default_Handler,     /* 1 PVD */
    Default_Handler,     /* 2 RTC */
    Default_Handler,     /* 3 FLASH */
    Default_Handler,     /* 4 RCC_CRS */
    Default_Handler,     /* 5 EXTI0_1 */
    Default_Handler,     /* 6 EXTI2_3 */
    EXTI4_15_IRQHandler, /* 7 EXTI4_15 (index 23) */
    Default_Handler,     /* 8 TSC */
    Default_Handler,     /* 9 DMA1_CH1 */
    Default_Handler,     /* 10 DMA1_CH2_3 */
    Default_Handler,     /* 11 DMA1_CH4_7 */
    Default_Handler,     /* 12 ADC_COMP */
    LPTIM1_IRQHandler,   /* 13 LPTIM1 (index 29) */
    Default_Handler,     /* 14 USART4_5 */
    TIM2_IRQHandler,     /* 15 TIM2 (index 31) */
    Default_Handler,     /* 16 TIM3 */
    Default_Handler,     /* 17 TIM6_DAC */
    Default_Handler,     /* 18 TIM7 */
    0,                   /* 19 reserved */
    Default_Handler,     /* 20 TIM21 */
    Default_Handler,     /* 21 I2C3 */
    Default_Handler,     /* 22 TIM22 */
    Default_Handler,     /* 23 I2C1 */
    Default_Handler,     /* 24 I2C2 */
    SPI1_IRQHandler,     /* 25 SPI1 (index 41) */
    Default_Handler,     /* 26 SPI2 */
    Default_Handler,     /* 27 USART1 */
    Default_Handler,     /* 28 USART2 */
    Default_Handler,     /* 29 RNG_LPUART1 */
    0,                   /* 30 reserved */
    USB_IRQHandler,      /* 31 USB (index 47) */
};

/* NMI, HardFault and any unexpected interrupt: system reset (deliberate difference from the reference,
 * which hung). Bank 1 then runs first and starts us again. */
void Default_Handler(void)
{
    platform_hook_pre_reset(PLATFORM_RESET_FAULT); /* the radio record is sealed first (usb.md 7.5 sub 0x05) */
    cpu_system_reset();
}

/* Bank 1 jumps here with its own state. Mask interrupts (open question 5, QUESTIONS.md), make sure the main
 * stack is the active one, load SP with the top of RAM, then continue in C. */
__attribute__((naked, noreturn)) void Reset_Handler(void)
{
    __asm volatile(
        "cpsid i            \n"
        "movs r0, #0        \n"
        "msr control, r0    \n" /* privileged, MSP */
        "isb                \n"
        "ldr r0, =_estack   \n"
        "mov sp, r0         \n"
        "bl reset_c_entry   \n"
        "b .                \n"
        ".ltorg             \n");
}

#define MAIN_STACK_FILL 0xA5A5A5A5u

uint32_t platform_main_stack_free(void)
{
    const volatile uint32_t *p = &_enoinit;
    while (p < &_estack && *p == MAIN_STACK_FILL) {
        p++;
    }
    return (uint32_t)((uintptr_t)p - (uintptr_t)&_enoinit);
}

__attribute__((used, noreturn)) void reset_c_entry(void)
{
    reset_c();
    for (;;) {
    }
}

static void reset_c(void)
{
    /* 2. Our vector table. */
    SCB->VTOR = (uint32_t)(uintptr_t)vector_table;
    cpu_dsb();
    cpu_isb();

    /* 3. .data (with .RamFunc) from flash, then .bss zeroed. Word copies: both ends are 4-byte aligned. */
    const uint32_t *src = &_sidata;
    for (uint32_t *dst = &_sdata; dst < &_edata;) {
        *dst++ = *src++;
    }
    for (uint32_t *dst = &_sbss; dst < &_ebss;) {
        *dst++ = 0u;
    }
    /* .noinit (after .bss, linker script) is deliberately left as found: the radio record survives a reset there
     * (usb.md 7.5 sub 0x05) and checks itself with a magic word and a CRC. */

    /* Paint the main stack below this frame (64 B margin) so its use can be measured (0xF0 sub 0x07). */
    uint32_t here;
    uint32_t *top = (uint32_t *)(((uintptr_t)&here - 64u) & ~(uintptr_t)3u);
    for (uint32_t *p = &_enoinit; p < top;) {
        *p++ = MAIN_STACK_FILL;
    }

    /* 4. No constructors. 5. main never returns. */
    (void)main();
}
