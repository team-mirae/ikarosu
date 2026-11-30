/*
 * GPIO helpers (one pin at a time) and the board's fixed pins. Read-modify-write helpers are not atomic:
 * call them from one context, or inside a critical section if a pin's port is shared across contexts.
 * Output levels go through BSRR/BRR, which are atomic.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef GPIO_H
#define GPIO_H

#include <stdbool.h>
#include <stdint.h>
#include "stm32l072_regs.h"

static inline void gpio_set_mode(gpio_regs_t *port, unsigned pin, uint32_t mode)
{
    port->MODER = (port->MODER & ~(3u << (2u * pin))) | ((mode & 3u) << (2u * pin));
}

static inline void gpio_set_pull(gpio_regs_t *port, unsigned pin, uint32_t pull)
{
    port->PUPDR = (port->PUPDR & ~(3u << (2u * pin))) | ((pull & 3u) << (2u * pin));
}

static inline void gpio_set_speed(gpio_regs_t *port, unsigned pin, uint32_t speed)
{
    port->OSPEEDR = (port->OSPEEDR & ~(3u << (2u * pin))) | ((speed & 3u) << (2u * pin));
}

static inline void gpio_set_otype(gpio_regs_t *port, unsigned pin, uint32_t otype)
{
    port->OTYPER = (port->OTYPER & ~(1u << pin)) | ((otype & 1u) << pin);
}

static inline void gpio_set_af(gpio_regs_t *port, unsigned pin, uint32_t af)
{
    volatile uint32_t *afr = &port->AFR[pin >> 3];
    unsigned shift = 4u * (pin & 7u);
    *afr = (*afr & ~(0xFu << shift)) | ((af & 0xFu) << shift);
}

static inline void gpio_high(gpio_regs_t *port, unsigned pin) { port->BSRR = 1u << pin; }
static inline void gpio_low(gpio_regs_t *port, unsigned pin) { port->BRR = 1u << pin; }
static inline void gpio_write(gpio_regs_t *port, unsigned pin, bool high)
{
    port->BSRR = high ? (1u << pin) : (1u << (pin + 16u));
}
static inline bool gpio_read(const gpio_regs_t *port, unsigned pin) { return (port->IDR >> pin) & 1u; }

/* Output with a defined level from the first moment: level first (BSRR), then type/pull, then MODER. */
static inline void gpio_output_init(gpio_regs_t *port, unsigned pin, bool high, uint32_t speed)
{
    gpio_write(port, pin, high);
    gpio_set_otype(port, pin, GPIO_OTYPE_PUSHPULL);
    gpio_set_pull(port, pin, GPIO_PULL_NONE);
    gpio_set_speed(port, pin, speed);
    gpio_set_mode(port, pin, GPIO_MODE_OUTPUT);
}

static inline void gpio_input_init(gpio_regs_t *port, unsigned pin, uint32_t pull)
{
    gpio_set_pull(port, pin, pull);
    gpio_set_mode(port, pin, GPIO_MODE_INPUT);
}

/* ---- Board pins owned by the platform layer -------------------------------------------------------- */

/* DIP switches (dip.md): active low, closed to GND when ON. */
#define DIP_SW1_PORT GPIOA
#define DIP_SW1_PIN  3u
#define DIP_SW2_PIN  4u  /* GPIOA */
#define DIP_SW3_PIN  5u  /* GPIOA */
#define DIP_SW4_PIN  6u  /* GPIOA */
#define DIP_SW5_PIN  7u  /* GPIOA */
#define DIP_SW6_PORT GPIOC
#define DIP_SW6_PIN  4u

/* Line to the Bluetooth module, high from early boot until the SPI slave is ready (platform.md, hybrid.md). */
#define PD2_PORT GPIOD
#define PD2_PIN  2u

/* LEDs (indicators.md 2): lit when driven high. */
#define LED0_PORT GPIOA  /* blue */
#define LED0_PIN  8u
#define LED1_PORT GPIOA  /* orange */
#define LED1_PIN  9u

/* Both LEDs as push-pull outputs, off (tasks.md, Startup order 2). Needs the GPIOA clock (platform_init). */
static inline void led_init(void)
{
    gpio_output_init(LED0_PORT, LED0_PIN, false, GPIO_SPEED_LOW);
    gpio_output_init(LED1_PORT, LED1_PIN, false, GPIO_SPEED_LOW);
}

static inline void led_set(unsigned led, bool on)
{
    if (led == 0u) {
        gpio_write(LED0_PORT, LED0_PIN, on);
    } else {
        gpio_write(LED1_PORT, LED1_PIN, on);
    }
}

/* Current DIP state for the PFU 0x05 reply (dip.md): bit i set = SW(i+1) ON (pin low). Pins read now. */
static inline uint8_t dip_read_all(void)
{
    uint32_t a = GPIOA->IDR, c = GPIOC->IDR;
    uint8_t on = 0;
    for (unsigned i = 0; i < 5u; i++) {
        if (!((a >> (DIP_SW1_PIN + i)) & 1u)) {
            on |= (uint8_t)(1u << i);
        }
    }
    if (!((c >> DIP_SW6_PIN) & 1u)) {
        on |= 1u << 5;
    }
    return on;
}

#endif /* GPIO_H */
