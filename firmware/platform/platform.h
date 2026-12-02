/*
 * ikarosu platform layer: what runs before the scheduler (archived-docs/20261202/spec/platform.md) and the platform services
 * other modules call (resets, NVIC priorities, EEPROM byte write, core-clock value).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdbool.h>
#include <stdint.h>

/* Core-clock value in Hz, used for every software delay and by FreeRTOS (configCPU_CLOCK_HZ).
 * 2,097,152 (MSI reset value) until the clock tree is set up, then 32,000,000 (platform.md, Clock tree).
 * The scan task's battery/USB clock switch updates it (hybrid.md). */
extern volatile uint32_t platform_core_clock_hz;
#define PLATFORM_CORE_CLOCK_RESET_HZ 2097152u
#define PLATFORM_CORE_CLOCK_USB_HZ   32000000u

/* NVIC priorities (0 = highest of 0..3), tasks.md "Interrupts" and platform.md "Timing and priorities".
 * Every IRQ is enabled with nvic_setup(irq, prio) (cm0plus.h), which writes the priority first. */
#define IRQ_PRIO_SPI1      0u
#define IRQ_PRIO_USB       2u
#define IRQ_PRIO_TIM2      3u
#define IRQ_PRIO_EXTI4_15  3u
#define IRQ_PRIO_LPTIM1    3u
/* SysTick and PendSV: lowest, written by the FreeRTOS port (SHPR3 bytes 0xFF). */

/* Platform init, in platform.md order: identity kept, SW6 check (may not return), PD2 high, Bank 1's NVIC
 * state cleared, clock tree, DIP pins, IRQ priorities, LEDs off, then the matrix hardware hook. */
void platform_init(void);

/* The USB-powered clock tree (platform.md, steps 1-17). Called by platform_init; exposed for the scan
 * task's return from the battery tree (hybrid.md decides what it reuses). */
void platform_clock_init_usb_tree(void);

/* SysTick-polled busy wait for at least `us` microseconds at the clock described by `hz`. Uses SysTick
 * without its interrupt; for use before the scheduler starts only (it reprograms SysTick and stops it). */
void platform_delay_us_at(uint32_t hz, uint32_t us);

/* Reset from flash: mask interrupts, SYSRESETREQ. Used by faults, RTOS assert and stack-overflow hook.
 * platform_reset() = platform_reset_why(PLATFORM_RESET_OTHER). */
__attribute__((noreturn)) void platform_reset(void);

/* Why this firmware reset the MCU (the radio record's reset cause, high nibble; usb.md 7.5 sub 0x05). */
#define PLATFORM_RESET_FAULT    1u /* HardFault, NMI or an unexpected interrupt (Default_Handler) */
#define PLATFORM_RESET_OTHER    2u /* platform_reset(): scheduler start failed, E0 handoff */
#define PLATFORM_RESET_RADIO    3u /* the radio stayed unresponsive at wake (hybrid.md 8.5) */
#define PLATFORM_RESET_USB_OFF  4u /* USB power while OFF from battery (hybrid.md 8.4, 9.2) */
#define PLATFORM_RESET_ADC      5u /* three passes in a row ended in an ADC timeout (ec-scan.md) */
#define PLATFORM_RESET_REBOOT   6u /* reboot: reset keycode, VIA bootloader jump */
#define PLATFORM_RESET_STACK    7u /* RTOS stack overflow check (configCHECK_FOR_STACK_OVERFLOW 2) */
#define PLATFORM_RESET_ASSERT   8u /* RTOS assert (configASSERT) */

/* Main stack (MSP: reset, then interrupts) bytes never used since boot: startup paints it below the entry frame;
 * counted from the end of .noinit up to the first changed word. */
uint32_t platform_main_stack_free(void);
__attribute__((noreturn)) void platform_reset_why(uint8_t why);

/* Called with the reason before every reset this firmware makes (weak no-op; the hybrid module seals its radio
 * record). Must not reset or block. */
void platform_hook_pre_reset(uint8_t why);

#ifdef PLATFORM_HOST_MODEL
#define PLATFORM_LONG_CALL
#else
#define PLATFORM_LONG_CALL __attribute__((long_call)) /* SRAM is out of BL range from Bank 2 */
#endif

/* ---- RAM-resident routines (platform/ramfunc.c, section .RamFunc, outside LTO) ------------------ */

/* "Bootloader jump" (platform.md, Ways back into Bank 1, 1): from RAM, mask interrupts, system reset.
 * The boot flag is untouched, so Bank 1 starts Bank 2 again: in effect a reboot. */
__attribute__((noreturn)) PLATFORM_LONG_CALL void platform_reboot(void);

/* SW6 path step 2 (platform.md, Ways back into Bank 1, 3.2): erase Bank 2's first 128-byte page from RAM
 * with interrupts masked, verify, system reset. Never returns. */
__attribute__((noreturn)) PLATFORM_LONG_CALL void platform_erase_bank2_vector_page(void);

/* Diagnostic word written by the vector-page erase (FLASH_SR error bits; bit 31 = verify mismatch).
 * Lives in RAM until the reset that follows (debugger only). */
extern volatile uint32_t platform_sw6_diag;

/* ---- Data EEPROM (platform/nvm.c) ---------------------------------------------------------------- */

/* Single-byte data-EEPROM write as platform.md, Ways back into Bank 1, 3.1: unlock PECR if PELOCK, wait
 * PELOCK = 0, wait BSY = 0, write, wait BSY = 0, set PELOCK. Returns false if FLASH_SR shows an error after
 * the write (the SW6 path ignores it). `addr` must be inside the data EEPROM. */
bool nvm_eeprom_write_byte(uint32_t addr, uint8_t value);

/* ---- SW6 (platform/sw6.c) ------------------------------------------------------------------------ */

/* dip.md, SW6: configure PC4 input + pull-up, settle, sample with timed spacing. If SW6 is stably ON,
 * clear the Bank 2 boot flag and erase the vector page (never returns). Otherwise returns. */
void platform_sw6_check(void);

/* ---- Hooks other modules provide (weak no-op defaults in platform.c) ----------------------------- */

/* platform.md step 5: matrix hardware init, settings record and calibration load (ec-scan.md,
 * calibration.md, eeprom.md). Runs once, before the scheduler, on the main stack. */
void platform_matrix_hw_init(void);

#endif /* PLATFORM_H */
