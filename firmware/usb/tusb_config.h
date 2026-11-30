/*
 * TinyUSB 0.21.0 configuration for ikarosu (usb.md 11): device only, full speed, STM32L0 FSDEV driver, no RTOS
 * layer (OPT_OS_NONE: the USB task is the only context that touches the stack; its event queue is guarded by
 * masking the USB interrupt, so no FreeRTOS mutex or semaphore is needed; QUESTIONS.md 14). No built-in class:
 * usb/hid_class.c is the only class driver.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef TUSB_CONFIG_H
#define TUSB_CONFIG_H

#define CFG_TUSB_MCU               OPT_MCU_STM32L0
#define CFG_TUSB_OS                OPT_OS_NONE
#define CFG_TUSB_DEBUG             0
#define CFG_TUSB_RHPORT0_MODE      (OPT_MODE_DEVICE | OPT_MODE_FULL_SPEED)
#define CFG_TUD_ENABLED            1
#define CFG_TUD_MAX_SPEED          OPT_MODE_FULL_SPEED

#define CFG_TUD_ENDPOINT0_SIZE     64
#define CFG_TUD_ENDPPOINT_MAX      7  /* endpoint numbers 0-6: Vial OUT is 0x06 (usb.md 5) */
#define CFG_TUD_TASK_QUEUE_SZ      8  /* drained at least every 2 ms while mounted (usb.md 9.2) */
#define CFG_TUD_INTERFACE_MAX      4

#define CFG_TUD_HID                0  /* usb/hid_class.c instead */
#define CFG_TUD_CDC                0
#define CFG_TUD_MSC                0
#define CFG_TUD_MIDI               0
#define CFG_TUD_VENDOR             0

#define CFG_TUSB_MEM_SECTION
#define CFG_TUSB_MEM_ALIGN         __attribute__((aligned(4)))

#endif /* TUSB_CONFIG_H */
