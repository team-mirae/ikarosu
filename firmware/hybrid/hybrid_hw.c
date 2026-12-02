/*
 * Hybrid hardware (archived-docs/20261202/spec/hybrid.md 2, 3, 5, 9). See hybrid_hw.h. Registers from RM0376.
 *
 * SPDX-License-Identifier: MIT
 */
#include "hybrid_hw.h"

#include "app.h"
#include "cm0plus.h"
#include "gpio.h"
#include "hybrid_link.h"
#include "hybrid_logic.h"
#include "platform.h"
#include "radio_record.h"
#include "scan.h"
#include "stm32l072_regs.h"

void vPortSetupTimerInterrupt(void); /* FreeRTOS ARM_CM0 port: SysTick reload + tickless limits */

volatile bool hyb_wake_armed;

#define CORE_HZ_BATTERY 4000000u

/* Pins the scan module owns, switched off for STOP (ec-scan.md, hybrid.md 9.1 step 2). */
#define PC_SENSOR_PWR (1u << 14)
#define PC_OPAMP      (1u << 7)
#define PC_DISCHARGE  (1u << 8)
#define PC_SELA       (1u << 6)
#define PB_ROWS_MUX   0xFC07u

/* ---- pins and SPI1 ---------------------------------------------------------------------------------------- */

static void af0(gpio_regs_t *port, unsigned pin, uint32_t speed)
{
    gpio_set_af(port, pin, 0u);
    gpio_set_speed(port, pin, speed);
    gpio_set_otype(port, pin, GPIO_OTYPE_PUSHPULL);
    gpio_set_mode(port, pin, GPIO_MODE_AF);
}

void hyb_hw_init(void)
{
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN | RCC_IOPENR_GPIOBEN | RCC_IOPENR_GPIOCEN | RCC_IOPENR_GPIODEN;
    (void)RCC->IOPENR;

    /* Power source (no pull set by firmware), button and battery thresholds (pull-up). */
    gpio_set_mode(GPIOC, HYB_PC_POWER_SRC, GPIO_MODE_INPUT);
    gpio_input_init(GPIOC, HYB_PC_BUTTON, GPIO_PULL_UP);
    gpio_input_init(GPIOB, HYB_PB_BAT15, GPIO_PULL_UP);
    gpio_input_init(GPIOB, HYB_PB_BAT5, GPIO_PULL_UP);
    gpio_input_init(GPIOB, HYB_PB_BAT0, GPIO_PULL_UP);

    /* Attention line, idle high. */
    gpio_output_init(GPIOB, HYB_PB_ATTN, true, GPIO_SPEED_LOW);

    /* SPI1: PA15 NSS, PB3 SCK, PB4 MISO (very high speed), PB5 MOSI, all AF0. Pulls left as found. */
    af0(GPIOA, 15u, GPIO_SPEED_LOW);
    af0(GPIOB, 3u, GPIO_SPEED_LOW);
    af0(GPIOB, 4u, GPIO_SPEED_VERY_HIGH);
    af0(GPIOB, 5u, GPIO_SPEED_LOW);

    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;
    (void)RCC->APB2ENR;
    RCC->APB2RSTR |= RCC_APB2RSTR_SPI1RST;
    RCC->APB2RSTR &= ~RCC_APB2RSTR_SPI1RST;
    SPI1->CR1 = SPI_CR1_CPOL | SPI_CR1_CPHA; /* slave, 8-bit, MSB first, hardware NSS */
    SPI1->CR2 = SPI_CR2_RXNEIE;
    SPI1->CR1 |= SPI_CR1_SPE;
    SPI_DR8(SPI1) = 0x00u; /* transmit register primed */

    /* Priorities written explicitly (deliberate difference: the reference relies on the reset value 0). */
    nvic_set_priority(IRQ_LPTIM1, IRQ_PRIO_LPTIM1);
    nvic_set_priority(IRQ_EXTI4_15, IRQ_PRIO_EXTI4_15);
    nvic_setup(IRQ_SPI1, IRQ_PRIO_SPI1);

    gpio_low(PD2_PORT, PD2_PIN); /* the SPI slave and its interrupt are ready */
}

bool hyb_pin_battery(void) { return gpio_read(GPIOC, HYB_PC_POWER_SRC); }
bool hyb_pin_button(void) { return !gpio_read(GPIOC, HYB_PC_BUTTON); }

uint8_t hyb_pin_level(void)
{
    uint32_t b = GPIOB->IDR;
    return hyb_battery_level(hyb_pin_battery(), (b >> HYB_PB_BAT0) & 1u, (b >> HYB_PB_BAT5) & 1u,
                             (b >> HYB_PB_BAT15) & 1u);
}

bool hyb_spi_busy(void) { return (SPI1->SR & SPI_SR_BSY) != 0u; }

/* ---- interrupts ------------------------------------------------------------------------------------------- */

void SPI1_IRQHandler(void)
{
    uint32_t sr = SPI1->SR; /* this read also clears FRE */
    if (sr & (SPI_SR_OVR | SPI_SR_FRE)) {
        link_spi_error(&g_link, (uint32_t)xTaskGetTickCountFromISR()); /* radio record */
    }
    if (sr & SPI_SR_OVR) {
        (void)SPI_DR8(SPI1); /* overrun: data then status clears it; the byte is discarded */
        (void)SPI1->SR;
    } else if (sr & SPI_SR_RXNE) {
        uint8_t b = SPI_DR8(SPI1);
        bool was_wake = g_link.link_wake;
        if (link_rx(&g_link, b, (uint32_t)xTaskGetTickCountFromISR())) {
            SPI_DR8(SPI1) = g_link.reply[0];
            SPI1->CR2 |= SPI_CR2_TXEIE;
        }
        if (!was_wake && g_link.link_wake && hyb_wake_armed) {
            BaseType_t woken = pdFALSE;
            vTaskNotifyGiveFromISR(scan_task_handle, &woken);
            portYIELD_FROM_ISR(woken);
        }
    }
    if ((SPI1->CR2 & SPI_CR2_TXEIE) && (SPI1->SR & SPI_SR_TXE)) {
        bool last;
        SPI_DR8(SPI1) = link_tx_next(&g_link, &last);
        if (last) {
            SPI1->CR2 &= ~SPI_CR2_TXEIE;
        }
    }
}

void EXTI4_15_IRQHandler(void)
{
    EXTI->PR = EXTI->PR & 0xFFF0u; /* lines 4-15 (only 5 and 13 are ever unmasked) */
    if (hyb_wake_armed) {
        BaseType_t woken = pdFALSE;
        vTaskNotifyGiveFromISR(scan_task_handle, &woken);
        portYIELD_FROM_ISR(woken);
    }
}

/* Never runs in practice: PRIMASK is set whenever LPTIM1 is enabled in the NVIC (9.1 step 4). */
void LPTIM1_IRQHandler(void) { LPTIM1->ICR = LPTIM_ICR_ARRMCF; }

/* ---- attention pulse (5.6) -------------------------------------------------------------------------------- */

static uint32_t tim2_count(void) { return TIM2->CNT; }
static uint32_t systick_count(void) { return SYSTICK->CVR; }

/* HYB_ATTN_PULSE_US (default 1600 µs, build setting) timed by a timer at either core clock: TIM2 (4 ticks per µs
 * at 4 and 32 MHz, its prescaler follows the clock), or SysTick at the core clock if the scan timer is not
 * counting (not expected). Host-tested through hybrid_logic.c at both clocks. */
void hyb_attention_pulse(void)
{
    gpio_low(GPIOB, HYB_PB_ATTN);
    if (TIM2->CR1 & TIM_CR1_CEN) {
        hyb_wait_up16(tim2_count, hyb_attn_tim2_ticks(HYB_ATTN_PULSE_US));
    } else if (SYSTICK->CSR & SYST_CSR_ENABLE) {
        hyb_wait_down(systick_count, SYSTICK->RVR, hyb_attn_systick_cycles(platform_core_clock_hz, HYB_ATTN_PULSE_US));
    }
    gpio_high(GPIOB, HYB_PB_ATTN);
}

/* ---- radio record (usb.md 7.5 sub 0x05) ------------------------------------------------------------------- */

uint32_t rrec_now(void) { return (uint32_t)xTaskGetTickCount(); }

uint32_t hyb_reset_csr(void) { return RCC->CSR; } /* read only: the flags are never cleared (RMVF) */

/* Every reset this firmware makes (platform_reset_why, Default_Handler, reboot) seals the record first. */
void platform_hook_pre_reset(uint8_t why)
{
    uint32_t m = cpu_irq_save();
    link_record_state(&g_link); /* the link state at the reset */
    rrec_pre_reset(why, rrec_now());
    cpu_irq_restore(m);
}

/* ---- clock switch (3) ------------------------------------------------------------------------------------- */

void hyb_clock_switch(bool battery)
{
    uint32_t m = cpu_irq_save();
    (void)scan_power_prepare_switch(); /* ADC disabled (bounded waits); a timeout is recovered by the scan */

    FLASH->ACR |= FLASH_ACR_LATENCY; /* 1 wait state during the switch */
    WAIT_UNTIL(FLASH->ACR & FLASH_ACR_LATENCY);
    RCC->CR |= RCC_CR_HSI16ON;
    WAIT_UNTIL(RCC->CR & RCC_CR_HSI16RDYF);
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_HSI16;
    WAIT_UNTIL((RCC->CFGR & RCC_CFGR_SWS) == RCC_CFGR_SWS_HSI16);
    RCC->CR &= ~RCC_CR_PLLON;
    WAIT_UNTIL(!(RCC->CR & RCC_CR_PLLRDY));
    if (battery) {
        RCC->CR |= RCC_CR_HSI16DIVEN; /* HSI16 / 4 */
        WAIT_UNTIL(RCC->CR & RCC_CR_HSI16DIVF);
    } else {
        RCC->CR &= ~RCC_CR_HSI16DIVEN;
        WAIT_UNTIL(!(RCC->CR & RCC_CR_HSI16DIVF));
    }
    /* battery: 4 MHz x4 /4 = 4 MHz (VCO 16 MHz); USB: 16 MHz x4 /2 = 32 MHz (VCO 64 MHz) */
    RCC->CFGR = (RCC->CFGR & ~(RCC_CFGR_PLLSRC | RCC_CFGR_PLLMUL | RCC_CFGR_PLLDIV)) | RCC_CFGR_PLLSRC_HSI16 |
                RCC_CFGR_PLLMUL_X4 | (battery ? RCC_CFGR_PLLDIV_4 : RCC_CFGR_PLLDIV_2);
    RCC->CR |= RCC_CR_PLLON;
    WAIT_UNTIL(RCC->CR & RCC_CR_PLLRDY);
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_PLL;
    WAIT_UNTIL((RCC->CFGR & RCC_CFGR_SWS) == RCC_CFGR_SWS_PLL);
    if (battery) {
        FLASH->ACR &= ~FLASH_ACR_LATENCY; /* 0 wait states at 4 MHz */
        WAIT_UNTIL(!(FLASH->ACR & FLASH_ACR_LATENCY));
        RCC->CR &= ~RCC_CR_MSION;
    }

    platform_core_clock_hz = battery ? CORE_HZ_BATTERY : PLATFORM_CORE_CLOCK_USB_HZ;
    vPortSetupTimerInterrupt(); /* SysTick reload and tickless limits for the new clock */
    (void)scan_power_finish_switch(battery);
    cpu_irq_restore(m);
}

/* ---- wake interrupts -------------------------------------------------------------------------------------- */

static void exti_port_c(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    (void)RCC->APB2ENR;
    SYSCFG->EXTICR[1] = (SYSCFG->EXTICR[1] & ~(0xFu << 4)) | (SYSCFG_EXTI_PORT_C << 4); /* line 5 */
    SYSCFG->EXTICR[3] = (SYSCFG->EXTICR[3] & ~(0xFu << 4)) | (SYSCFG_EXTI_PORT_C << 4); /* line 13 */
}

void hyb_wake_irqs(bool on)
{
    const uint32_t lines = (1u << HYB_PC_BUTTON) | (1u << HYB_PC_POWER_SRC);
    if (on) {
        exti_port_c();
        EXTI->RTSR |= lines;
        EXTI->FTSR |= lines;
        EXTI->PR = lines;
        EXTI->IMR |= lines;
        hyb_wake_armed = true;
        nvic_setup(IRQ_EXTI4_15, IRQ_PRIO_EXTI4_15);
    } else {
        hyb_wake_armed = false;
        EXTI->IMR &= ~lines;
        EXTI->PR = lines;
        nvic_disable(IRQ_EXTI4_15);
        nvic_clear_pending(IRQ_EXTI4_15);
    }
}

/* ---- link resets ------------------------------------------------------------------------------------------ */

static void spi_tx_idle(void)
{
    SPI1->CR2 &= ~SPI_CR2_TXEIE;
    SPI_DR8(SPI1) = 0x00u;
}

void hyb_link_reset(void)
{
    uint32_t m = cpu_irq_save();
    link_reset_after_stop(&g_link);
    spi_tx_idle();
    cpu_irq_restore(m);
}

void hyb_link_discard(void)
{
    uint32_t m = cpu_irq_save();
    link_drop_request(&g_link, rrec_now()); /* request log: dropped by the timeout */
    g_link.reply_active = false;
    spi_tx_idle();
    cpu_irq_restore(m);
}

/* ---- STOP (9) --------------------------------------------------------------------------------------------- */

static uint16_t lptim_count(void)
{
    uint16_t a, b;
    do { /* asynchronous counter: read until two reads agree (RM0376 LPTIM) */
        a = (uint16_t)LPTIM1->CNT;
        b = (uint16_t)LPTIM1->CNT;
    } while (a != b);
    return a;
}

static void stop_checks(void)
{
    IWDG->KR = IWDG_KEY_REFRESH;
    if (!hyb_pin_battery()) {
        platform_reset_why(PLATFORM_RESET_USB_OFF); /* USB power: the bootloader restarts cleanly */
    }
}

static void stop_cycle(void)
{
    EXTI->PR = (1u << HYB_PC_BUTTON) | (1u << HYB_PC_POWER_SRC) | (1u << EXTI_LINE_LPTIM1);
    LPTIM1->ICR = LPTIM_ICR_ARRMCF;
    NVIC_ICPR = 0xFFFFFFFFu;
    PWR->CR = (PWR->CR & ~PWR_CR_PDDS) | PWR_CR_CWUF | PWR_CR_LPSDSR;
    SCB->SCR |= SCB_SCR_SLEEPDEEP;
    cpu_dsb();
    cpu_wfi();
    SCB->SCR &= ~SCB_SCR_SLEEPDEEP;
}

bool hyb_stop(bool deep, bool held)
{
    /* 1. Save. */
    uint32_t primask = cpu_primask_get();
    cpu_irq_disable();
    uint32_t cfgr = RCC->CFGR, hsidiv = RCC->CR & RCC_CR_HSI16DIVEN, core = platform_core_clock_hz;
    uint32_t iser = NVIC_ISER;
    uint32_t imr = EXTI->IMR, emr = EXTI->EMR, rtsr = EXTI->RTSR, ftsr = EXTI->FTSR;
    uint32_t cr1 = SYSCFG->EXTICR[1], cr3 = SYSCFG->EXTICR[3];
    uint32_t rows = GPIOB->ODR & PB_ROWS_MUX;
    uint32_t spi_cr1 = SPI1->CR1, pwr_cr = PWR->CR;

    /* 2. Peripherals and pins off. */
    scan_timer_stop();
    SPI1->CR1 &= ~SPI_CR1_SPE;
    if (ADC1->CR & ADC_CR_ADEN) {
        ADC1->CR |= ADC_CR_ADDIS;
        for (uint32_t n = 100000u; (ADC1->CR & ADC_CR_ADEN) && n; n--) {
        }
    }
    ADC1->CR &= ~ADC_CR_ADVREGEN;
    GPIOC->BRR = PC_SENSOR_PWR | PC_OPAMP | PC_DISCHARGE | PC_SELA;
    led_set(0, false);
    led_set(1, false);
    GPIOB->BRR = PB_ROWS_MUX;

    /* 3. SysTick off, its and PendSV's pending state cleared. */
    SYSTICK->CSR = 0u;
    SCB->ICSR = SCB_ICSR_PENDSTCLR | SCB_ICSR_PENDSVCLR;

    /* 4. Wake sources: PC5 both edges (not deep), PC13 falling, LPTIM1 (line 29) rising. */
    exti_port_c();
    const uint32_t btn = deep ? 0u : (1u << HYB_PC_BUTTON);
    EXTI->IMR = btn | (1u << HYB_PC_POWER_SRC) | (1u << EXTI_LINE_LPTIM1);
    EXTI->EMR = 0u;
    EXTI->RTSR = btn | (1u << EXTI_LINE_LPTIM1);
    EXTI->FTSR = btn | (1u << HYB_PC_POWER_SRC);
    RCC->CSR |= RCC_CSR_LSION;
    WAIT_UNTIL(RCC->CSR & RCC_CSR_LSIRDY);
    RCC->APB1ENR |= RCC_APB1ENR_LPTIM1EN;
    (void)RCC->APB1ENR;
    RCC->CCIPR = (RCC->CCIPR & ~RCC_CCIPR_LPTIM1SEL) | (1u << RCC_CCIPR_LPTIM1SEL_Pos); /* LSI */
    LPTIM1->CR = 0u;
    LPTIM1->CFGR = 7u << LPTIM_CFGR_PRESC_Pos; /* /128, internal clock, continuous */
    LPTIM1->IER = LPTIM_IER_ARRMIE;            /* written while disabled */
    LPTIM1->CR = LPTIM_CR_ENABLE;
    LPTIM1->ICR = LPTIM_ICR_ARROKCF;
    LPTIM1->ARR = HYB_LPTIM_ARR;
    for (uint32_t n = 100000u; !(LPTIM1->ISR & LPTIM_ISR_ARROK) && n; n--) {
    }
    LPTIM1->ICR = LPTIM_ICR_ARROKCF | LPTIM_ICR_ARRMCF;
    LPTIM1->CR = LPTIM_CR_ENABLE | LPTIM_CR_CNTSTRT;
    NVIC_ICER = 0xFFFFFFFFu;
    NVIC_ICPR = 0xFFFFFFFFu;
    nvic_set_priority(IRQ_LPTIM1, IRQ_PRIO_LPTIM1); /* deliberate difference: set explicitly */
    nvic_set_priority(IRQ_EXTI4_15, IRQ_PRIO_EXTI4_15);
    NVIC_ISER = (1u << IRQ_EXTI4_15) | (1u << IRQ_LPTIM1);

    /* 5. No debugger attached: no debug clocks in sleep/STOP/standby. */
    if (!(CORE_DHCSR & CORE_DHCSR_C_DEBUGEN)) {
        RCC->APB2ENR |= RCC_APB2ENR_DBGEN;
        (void)RCC->APB2ENR;
        DBGMCU_CR &= ~(DBGMCU_CR_DBG_SLEEP | DBGMCU_CR_DBG_STOP | DBGMCU_CR_DBG_STANDBY);
    }

    /* 6. USB fully off (normally already torn down by the USB task on battery). */
    if (RCC->APB1ENR & RCC_APB1ENR_USBEN) {
        USB->BCDR &= ~USB_BCDR_DPPU;
        USB->CNTR = USB_CNTR_FRES | USB_CNTR_PDWN;
    }
    RCC->APB1ENR &= ~(RCC_APB1ENR_USBEN | RCC_APB1ENR_CRSEN);
    RCC->CRRCR &= ~RCC_CRRCR_HSI48ON;
    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    SYSCFG->CFGR3 &= ~(SYSCFG_CFGR3_ENREF_HSI48 | SYSCFG_CFGR3_ENBUF_VREFINT_ADC | SYSCFG_CFGR3_ENBUF_SENSOR_ADC);

    /* 7. Run from HSI16; PLL and MSI off; wake from STOP on HSI16. */
    RCC->CR |= RCC_CR_HSI16ON;
    WAIT_UNTIL(RCC->CR & RCC_CR_HSI16RDYF);
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_HSI16 | RCC_CFGR_STOPWUCK;
    WAIT_UNTIL((RCC->CFGR & RCC_CFGR_SWS) == RCC_CFGR_SWS_HSI16);
    RCC->CR &= ~(RCC_CR_PLLON | RCC_CR_MSION);
    WAIT_UNTIL(!(RCC->CR & RCC_CR_PLLRDY));

    /* 9.2/9.3: STOP cycles; the button is timed in LPTIM ticks. */
    hyb_offbtn_t ob;
    hyb_offbtn_start(&ob);
    if (!held) {
        ob.state = HYB_OFF_IDLE;
    }
    uint32_t ticks = 0u;
    uint16_t last = lptim_count();
    bool wake = false;
    for (;;) {
        stop_checks();
        uint16_t c = lptim_count();
        ticks += (uint32_t)((c + (HYB_LPTIM_ARR + 1u) - last) % (HYB_LPTIM_ARR + 1u));
        last = c;
        if (!deep) {
            hyb_offbtn_event_t ev = hyb_offbtn_poll(&ob, &HYB_OFFBTN_TICKS, hyb_pin_button(), ticks);
            led_set(0, ob.led0);
            led_set(1, ob.orange);
            if (ev == HYB_OFFBTN_WAKE) {
                wake = true;
                break;
            }
            if (ev == HYB_OFFBTN_RETRY) {
                break; /* the 10 s warning ran and the button is up: leave without wake */
            }
            if (ob.state == HYB_OFF_HELD || (ob.state == HYB_OFF_WARN && ob.orange)) {
                continue; /* timing a hold: poll the counter, no STOP */
            }
        }
        stop_cycle();
    }
    led_set(0, false);
    led_set(1, false);

    /* 9.4 Exit. 1: HSI16, PLL with the saved configuration, system clock back. */
    RCC->CR |= RCC_CR_HSI16ON;
    WAIT_UNTIL(RCC->CR & RCC_CR_HSI16RDYF);
    RCC->CR = (RCC->CR & ~RCC_CR_HSI16DIVEN) | hsidiv;
    WAIT_UNTIL(((RCC->CR & RCC_CR_HSI16DIVF) != 0u) == (hsidiv != 0u));
    RCC->CFGR = (cfgr & ~RCC_CFGR_SW) | RCC_CFGR_SW_HSI16;
    RCC->CR |= RCC_CR_PLLON;
    WAIT_UNTIL(RCC->CR & RCC_CR_PLLRDY);
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | (cfgr & RCC_CFGR_SW);
    WAIT_UNTIL((RCC->CFGR & RCC_CFGR_SWS) == ((cfgr & RCC_CFGR_SW) << 2));
    platform_core_clock_hz = core;
    PWR->CR = pwr_cr;
    EXTI->IMR = imr;
    EXTI->EMR = emr;
    EXTI->RTSR = rtsr;
    EXTI->FTSR = ftsr;
    SYSCFG->EXTICR[1] = cr1;
    SYSCFG->EXTICR[3] = cr3;
    GPIOB->BSRR = rows | ((~rows & PB_ROWS_MUX) << 16);

    /* 2. With wake: sensor power and ADC regulator on, ~10 ms (3 LPTIM ticks). */
    if (wake) {
        GPIOC->BSRR = PC_SENSOR_PWR;
        ADC1->CR |= ADC_CR_ADVREGEN;
        uint32_t t = 0u;
        last = lptim_count();
        while (t < 3u) {
            uint16_t c = lptim_count();
            t += (uint32_t)((c + (HYB_LPTIM_ARR + 1u) - last) % (HYB_LPTIM_ARR + 1u));
            last = c;
        }
    }

    /* 3. LPTIM off; SPI data and status discarded; link state reset ("hello seen" kept). */
    LPTIM1->CR = 0u;
    RCC->APB1ENR &= ~RCC_APB1ENR_LPTIM1EN;
    (void)SPI_DR8(SPI1);
    (void)SPI1->SR;
    link_reset_after_stop(&g_link);
    SPI1->CR2 &= ~SPI_CR2_TXEIE;

    /* 4. SPI1 back; NVIC cleared, SysTick for the saved clock, NVIC enables and PRIMASK restored. */
    SPI1->CR1 = spi_cr1;
    SPI_DR8(SPI1) = 0x00u;
    EXTI->PR = (1u << HYB_PC_BUTTON) | (1u << HYB_PC_POWER_SRC) | (1u << EXTI_LINE_LPTIM1);
    NVIC_ICER = 0xFFFFFFFFu;
    NVIC_ICPR = 0xFFFFFFFFu;
    vPortSetupTimerInterrupt();
    NVIC_ISER = iser;
    cpu_primask_set(primask);
    return wake;
}
