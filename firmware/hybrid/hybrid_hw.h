/*
 * Hybrid hardware (archived-docs/20261202/spec/hybrid.md 2, 3, 5.6, 9): pins, the SPI1 slave link and its interrupt, the attention
 * pulse, the power-source clock switch, the PC5/PC13 wake interrupts, and STOP mode with LPTIM1. Target only.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef HYBRID_HW_H
#define HYBRID_HW_H

#include <stdbool.h>
#include <stdint.h>

/* Pins (hybrid.md 2). */
#define HYB_PC_POWER_SRC 13u /* PC13: high = battery */
#define HYB_PC_BUTTON    5u  /* PC5: low = pressed */
#define HYB_PB_ATTN      6u  /* PB6: attention, idle high */
#define HYB_PB_BAT15     7u  /* PB7-PB9: battery thresholds, active low */
#define HYB_PB_BAT5      8u
#define HYB_PB_BAT0      9u

/* LPTIM1 in STOP: LSI / 128, auto-reload 500 (a wake every 501 ticks). */
#define HYB_LPTIM_ARR    500u

/* Pins, SPI1 slave (mode 3, receive interrupt, transmit primed 0x00), SPI1 priority 0, LPTIM1 and EXTI4_15
 * priorities 3, then PD2 low (the SPI slave is ready). Scan task start, before the first pass. */
void hyb_hw_init(void);

bool hyb_pin_battery(void);
bool hyb_pin_button(void);
uint8_t hyb_pin_level(void); /* hyb_battery_level of the live pins */
bool hyb_spi_busy(void);

/* Attention: PB6 low for HYB_ATTN_PULSE_US (hybrid_logic.h; default 1600 µs, build setting), a busy wait timed
 * by TIM2's 4 MHz count (SysTick if TIM2 is stopped), then high. */
void hyb_attention_pulse(void);

/* RCC_CSR as found at boot (reset flags, bits 24-31), for the radio record's reset cause. */
uint32_t hyb_reset_csr(void);

/* Switch the core clock for the power source (hybrid.md 3, platform.md "Battery tree"): one interrupt-masked
 * section with the scan module's ADC/TIM2 hooks, flash latency, SysTick reload. */
void hyb_clock_switch(bool battery);

/* PC5/PC13 edge interrupts as wake sources for the scan task (sleep, soft-OFF). */
void hyb_wake_irqs(bool on);
extern volatile bool hyb_wake_armed;

/* Reset the link state as after STOP (9.4 step 3) and the SPI transmit side (data register 0x00, transmit
 * interrupt off), with interrupts masked. */
void hyb_link_reset(void);

/* OFF exchange timeout (8.4): clear the request and any reply, transmit register 0x00. */
void hyb_link_discard(void);

/* STOP mode (9): returns after the exit sequence; true = wake (back ON), false = stay OFF (idle retry, then STOP
 * again). `deep`: button masked. `held`: the button that caused OFF is still down. The link state is reset
 * inside (9.4 step 3). Never returns if USB power appears (MCU reset). */
bool hyb_stop(bool deep, bool held);

#endif /* HYBRID_HW_H */
