/*
 * Cortex-M0+ core helpers (ARMv6-M): interrupt masking, barriers, NVIC enable/priority, system reset.
 * Written from the ARMv6-M Architecture Reference Manual. Not derived from CMSIS.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CM0PLUS_H
#define CM0PLUS_H

#include <stdint.h>
#include "stm32l072_regs.h"

#ifdef PLATFORM_HOST_MODEL
/* Host tests: the core instructions are modelled by the test harness. */
void cpu_irq_disable(void);
void cpu_irq_enable(void);
static inline void cpu_dsb(void) {}
static inline void cpu_isb(void) {}
static inline void cpu_wfi(void) {}
static inline void cpu_nop(void) {}
uint32_t cpu_primask_get(void);
void cpu_primask_set(uint32_t v);
#else
static inline __attribute__((always_inline)) void cpu_irq_disable(void) { __asm volatile("cpsid i" ::: "memory"); }
static inline __attribute__((always_inline)) void cpu_irq_enable(void) { __asm volatile("cpsie i" ::: "memory"); }
static inline __attribute__((always_inline)) void cpu_dsb(void) { __asm volatile("dsb 0xF" ::: "memory"); }
static inline __attribute__((always_inline)) void cpu_isb(void) { __asm volatile("isb 0xF" ::: "memory"); }
static inline __attribute__((always_inline)) void cpu_wfi(void) { __asm volatile("wfi" ::: "memory"); }
static inline __attribute__((always_inline)) void cpu_nop(void) { __asm volatile("nop"); }

static inline __attribute__((always_inline)) uint32_t cpu_primask_get(void)
{
    uint32_t r;
    __asm volatile("mrs %0, primask" : "=r"(r)::"memory");
    return r;
}

static inline __attribute__((always_inline)) void cpu_primask_set(uint32_t v)
{
    __asm volatile("msr primask, %0" ::"r"(v) : "memory");
}

#endif /* PLATFORM_HOST_MODEL */

/* Poll a hardware flag with no timeout (platform.md: clock-ready waits never time out). On the host the
 * harness advances its register model between polls. */
#ifdef PLATFORM_HOST_MODEL
void host_model_step(void);
#define WAIT_UNTIL(cond) do { host_model_step(); } while (!(cond))
#else
#define WAIT_UNTIL(cond) do { while (!(cond)) { } } while (0)
#endif

/* Interrupt-masking critical section for code outside the RTOS (nestable through the saved value). */
static inline __attribute__((always_inline)) uint32_t cpu_irq_save(void)
{
    uint32_t m = cpu_primask_get();
    cpu_irq_disable();
    return m;
}

static inline __attribute__((always_inline)) void cpu_irq_restore(uint32_t m) { cpu_primask_set(m); }

static inline void nvic_enable(unsigned irq) { NVIC_ISER = 1u << (irq & 31u); }
static inline void nvic_disable(unsigned irq)
{
    NVIC_ICER = 1u << (irq & 31u);
    cpu_dsb();
    cpu_isb();
}
static inline void nvic_clear_pending(unsigned irq) { NVIC_ICPR = 1u << (irq & 31u); }
static inline void nvic_set_pending(unsigned irq) { NVIC_ISPR = 1u << (irq & 31u); }

/* Priority 0 (highest) .. 3. ARMv6-M allows only word accesses to the IPR registers. */
static inline void nvic_set_priority(unsigned irq, unsigned prio)
{
    volatile uint32_t *ipr = PERIPH(volatile uint32_t, NVIC_IPR_BASE + 4u * (irq >> 2));
    unsigned shift = 8u * (irq & 3u);
    *ipr = (*ipr & ~(0xFFu << shift)) | (NVIC_PRIO_VALUE(prio & 3u) << shift);
}

/* Every IRQ the firmware enables goes through this: priority first, then enable (tasks.md, Interrupts). */
static inline void nvic_setup(unsigned irq, unsigned prio)
{
    nvic_set_priority(irq, prio);
    nvic_clear_pending(irq);
    nvic_enable(irq);
}

/* System reset through SCB_AIRCR.SYSRESETREQ. After it, Bank 1 runs first and starts Bank 2 again. */
#ifdef PLATFORM_HOST_MODEL
__attribute__((noreturn)) void cpu_system_reset(void); /* the harness longjmps out */
#else
static inline __attribute__((always_inline, noreturn)) void cpu_system_reset(void)
{
    cpu_dsb();
    SCB->AIRCR = SCB_AIRCR_VECTKEY | SCB_AIRCR_SYSRESETREQ;
    cpu_dsb();
    for (;;) {
        cpu_nop();
    }
}
#endif

#endif /* CM0PLUS_H */
