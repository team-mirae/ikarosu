/*
 * Stand-in for ST's device header, which TinyUSB's FSDEV driver includes for CFG_TUSB_MCU = OPT_MCU_STM32L0
 * (portable/st/stm32_fsdev/fsdev_stm32.h). Written by hand from platform/stm32l072_regs.h and cm0plus.h; it
 * provides only the names the driver uses (QUESTIONS.md 13). Not derived from ST's or Arm's CMSIS headers.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef IKAROSU_STM32L0XX_STANDIN_H
#define IKAROSU_STM32L0XX_STANDIN_H

#include <stdint.h>

#include "cm0plus.h"
#include "stm32l072_regs.h"

/* FSDEV register block and packet memory (RM0376 31.6, 2.2): USB_BASE comes from stm32l072_regs.h. */
#define USB_PMAADDR USB_PMA_BASE

/* The USB interrupt (IRQ 31). The driver enables/disables it through these; its priority (2) is written by the
 * platform before and again by usb_device_init (tasks.md: every priority before the enable). */
typedef int IRQn_Type;
#define USB_IRQn ((IRQn_Type)IRQ_USB)

static inline void NVIC_EnableIRQ(IRQn_Type irq) { nvic_enable((unsigned)irq); }
static inline void NVIC_DisableIRQ(IRQn_Type irq) { nvic_disable((unsigned)irq); }

#define __DSB() cpu_dsb()
#define __ISB() cpu_isb()

#endif /* IKAROSU_STM32L0XX_STANDIN_H */
