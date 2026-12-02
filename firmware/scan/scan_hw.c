/*
 * Flash-resident hardware side of the EC scan: pins, ADC initialisation and states, the start and end of a
 * pass, the bounded ADC waits and their recovery, and the power-source switch hooks for the hybrid module.
 * archived-docs/20261202/spec/ec-scan.md ("Initialisation", "Start of pass", "End of pass", "ADC states").
 *
 * Runs in the scan task (and once before the scheduler from platform_matrix_hw_init). Compiled for the host
 * tests too, against the register model.
 *
 * SPDX-License-Identifier: MIT
 */
#include "scan.h"
#include "scan_internal.h"

#include "cm0plus.h"
#include "gpio.h"
#include "settings_record.h"

/* Open question ec-scan.md 1: the reference starts conversions on battery with ADEN = 0 (AUTOFF set). 0 keeps
 * that behaviour; 1 enables the ADC on battery as RM0376 describes (QUESTIONS.md, scan). */
#ifndef SCAN_BATTERY_ADEN
#define SCAN_BATTERY_ADEN 0
#endif

bool scan_on_battery;
bool scan_os_applied;
uint8_t scan_rate_applied = 0xFFu;
bool scan_timer_running;
bool scan_adc_needs_recovery;

static inline uint16_t tim_now(void) { return (uint16_t)TIM2->CNT; }

/* ---- Bounded waits (ec-scan.md "ADC states": every wait gives up after 1 ms, timer-measured) ---- */

typedef struct {
    uint16_t start;
    uint32_t polls;
    uint32_t max_polls;
} deadline_t;

static void deadline_start(deadline_t *d)
{
    d->start = tim_now();
    d->polls = 0u;
    /* Before the scan timer runs (boot, on the main stack) there is no 4 MHz count: bound by polls, at
     * least 8 core cycles each, so the limit is >= 1 ms. */
    d->max_polls = platform_core_clock_hz / 8000u;
}

static bool deadline_expired(deadline_t *d)
{
    if (scan_timer_running) {
        return (uint16_t)(tim_now() - d->start) >= SCAN_ADC_WAIT_TICKS;
    }
    return ++d->polls >= d->max_polls;
}

/* Evaluates to true once `cond` holds, false if it still doesn't after 1 ms. */
#define WAIT_1MS(cond)                          \
    __extension__({                             \
        deadline_t d_;                          \
        deadline_start(&d_);                    \
        bool ok_ = true;                        \
        while (!(cond)) {                       \
            SCAN_HW_SYNC();                     \
            if (deadline_expired(&d_)) {        \
                ok_ = (cond);                   \
                break;                          \
            }                                   \
        }                                       \
        ok_;                                    \
    })

/* Init-time polls (ec-scan.md "Initialisation" 5): bounded by count, no failure handling. */
#define WAIT_POLLS(cond, polls)                         \
    do {                                                \
        for (uint32_t n_ = (polls); n_ && !(cond); n_--) { \
            SCAN_HW_SYNC();                             \
        }                                               \
    } while (0)

static void delay_us(uint32_t us)
{
    if (scan_timer_running) {
        while (us) {
            uint32_t chunk = us > 10000u ? 10000u : us;
            uint16_t t0 = tim_now();
            while ((uint16_t)(tim_now() - t0) < chunk * SCAN_TICKS_PER_US) {
                SCAN_HW_SYNC();
            }
            us -= chunk;
        }
    } else {
        platform_delay_us_at(platform_core_clock_hz, us); /* before the scheduler only */
    }
}

/* ---- ADC primitives --------------------------------------------------------------------------------- */

static inline void adc_cr_set(uint32_t bit)
{
    ADC1->CR = (ADC1->CR & ADC_CR_ADVREGEN) | bit; /* CR's other bits are set-only: write 1 to act */
    SCAN_HW_SYNC();
}

/* ADDIS when enabled: wait ADSTART = 0, ADDIS, wait ADEN = 0. */
static bool adc_disable(void)
{
    adc_regs_t *adc = ADC1;
    if (!(adc->CR & ADC_CR_ADEN)) {
        return true;
    }
    if (!WAIT_1MS(!(adc->CR & ADC_CR_ADSTART))) {
        return false;
    }
    adc_cr_set(ADC_CR_ADDIS);
    return WAIT_1MS(!(adc->CR & ADC_CR_ADEN));
}

/* Wait for a pending ADDIS, then ADEN with ADRDY cleared first, wait ADRDY. */
static bool adc_enable(void)
{
    adc_regs_t *adc = ADC1;
    if (!WAIT_1MS(!(adc->CR & ADC_CR_ADDIS))) {
        return false;
    }
    if (adc->CR & ADC_CR_ADEN) {
        return true;
    }
    adc->ISR = ADC_ISR_ADRDY;
    SCAN_HW_SYNC();
    adc_cr_set(ADC_CR_ADEN);
    return WAIT_1MS(adc->ISR & ADC_ISR_ADRDY);
}

/* ---- Initialisation ---------------------------------------------------------------------------------- */

static void pin_output_keep_level(gpio_regs_t *port, unsigned pin)
{
    gpio_set_otype(port, pin, GPIO_OTYPE_PUSHPULL);
    gpio_set_pull(port, pin, GPIO_PULL_NONE);
    gpio_set_speed(port, pin, GPIO_SPEED_VERY_HIGH);
    gpio_set_mode(port, pin, GPIO_MODE_OUTPUT);
}

void scan_gpio_init(void)
{
    /* 1. GPIO A-D clocks. */
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN | RCC_IOPENR_GPIOBEN | RCC_IOPENR_GPIOCEN | RCC_IOPENR_GPIODEN;
    (void)RCC->IOPENR;

    /* 2. Rows high first; PB12-PB15 keep their level (reset: low) until the first pass. */
    GPIOB->BSRR = SCAN_ROW_PINS_MASK;
    for (unsigned pin = 0; pin < 16u; pin++) {
        if ((SCAN_ROW_PINS_MASK | SCAN_MUX_ADDR_MASK | SCAN_PB_SELB) & (1u << pin)) {
            pin_output_keep_level(GPIOB, pin);
        }
    }

    /* 3. PC6, PC7, PC8 low; PC14 high (sensor board on). */
    GPIOC->BSRR = SCAN_PC_SENSOR_PWR | ((SCAN_PC_SELA | SCAN_PC_OPAMP | SCAN_PC_DISCHARGE) << 16);
    pin_output_keep_level(GPIOC, 6u);
    pin_output_keep_level(GPIOC, 7u);
    pin_output_keep_level(GPIOC, 8u);
    pin_output_keep_level(GPIOC, 14u);

    /* 4. PA1 analog. */
    gpio_set_pull(GPIOA, SCAN_PA_ADC_PIN, GPIO_PULL_NONE);
    gpio_set_mode(GPIOA, SCAN_PA_ADC_PIN, GPIO_MODE_ANALOG);
}

void scan_adc_init(bool battery)
{
    adc_regs_t *adc = ADC1;
    RCC->APB2ENR |= RCC_APB2ENR_ADCEN;
    (void)RCC->APB2ENR;
    RCC->APB2RSTR |= RCC_APB2RSTR_ADCRST;
    RCC->APB2RSTR &= ~RCC_APB2RSTR_ADCRST;
    SCAN_HW_SYNC();

    /* Regulator, then >= 2 ms measured with a timer (deliberate difference: no uncalibrated loop). */
    adc->CR = ADC_CR_ADVREGEN;
    SCAN_HW_SYNC();
    delay_us(SCAN_ADC_VREG_US);

    adc_cr_set(ADC_CR_ADCAL);
    WAIT_POLLS(!(adc->CR & ADC_CR_ADCAL), SCAN_ADC_INIT_POLLS);

    adc->CFGR1 = battery ? ADC_CFGR1_AUTOFF : 0u; /* 12-bit, right-aligned, single, software trigger */
    adc->CFGR2 = battery ? SCAN_CFGR2_CKMODE_BAT : SCAN_CFGR2_CKMODE_USB; /* oversampling off */
    adc->CHSELR = 1u << SCAN_ADC_CHANNEL;
    adc->SMPR = 0u; /* 1.5 ADC clock cycles */
    SCAN_HW_SYNC();
    scan_os_applied = false;

    if (!battery || SCAN_BATTERY_ADEN) {
        adc->ISR = ADC_ISR_ADRDY;
        SCAN_HW_SYNC();
        adc_cr_set(ADC_CR_ADEN);
        WAIT_POLLS(adc->ISR & ADC_ISR_ADRDY, SCAN_ADC_INIT_POLLS);
    }
}

void scan_adc_recover(void)
{
    (void)adc_disable(); /* bounded; the reset below clears whatever is stuck */
    RCC->APB2ENR &= ~RCC_APB2ENR_ADCEN;
    SCAN_HW_SYNC();
    scan_adc_init(scan_on_battery); /* clock on, reset pulse, regulator, calibration, configuration */
    scan_adc_needs_recovery = false;
}

/* platform.md step 5: before the scheduler, on the main stack. */
void platform_matrix_hw_init(void)
{
    scan_gpio_init();
    scan_adc_init(false); /* the platform tree is the USB one (32 MHz); the hybrid module switches later */
    (void)settings_record_load();
    scan_calib_init();
    scan_diag_init();
}

/* ---- One pass --------------------------------------------------------------------------------------- */

/* ec-scan.md "Start of pass" 2: oversampling change, and on USB make sure the ADC is enabled. */
static bool adc_prepare(bool battery, unsigned eff)
{
    adc_regs_t *adc = ADC1;
    bool os = scan_oversampling_wanted(battery, eff, g_settings.oversampling, g_settings.bt_oversampling);
    if (os != scan_os_applied) {
        if (!WAIT_1MS(!(adc->CR & ADC_CR_ADSTART)) || !adc_disable()) {
            return false;
        }
        adc->CFGR2 = (adc->CFGR2 & ~SCAN_CFGR2_OVS_BITS) | (os ? SCAN_CFGR2_OVS_4X : 0u);
        SCAN_HW_SYNC();
        scan_os_applied = os;
    }
    if (!battery || SCAN_BATTERY_ADEN) {
        return adc_enable();
    }
    return true;
}

scan_pass_result_t scan_pass(uint16_t *matrix)
{
    bool battery = scan_on_battery;
    unsigned eff = scan_effective_rate(battery, g_settings.scan_rate);

    /* 1. Sensor power re-asserted, PD2 low. */
    GPIOC->BSRR = SCAN_PC_SENSOR_PWR;
    GPIOD->BRR = SCAN_PD_PD2;
    SCAN_HW_SYNC();

    /* 2. ADC. A timeout ends the pass before any cell: every key keeps its state. */
    if (scan_adc_needs_recovery || !adc_prepare(battery, eff)) {
        scan_adc_needs_recovery = true;
        scan_diag_note_adc_timeout();
        return SCAN_PASS_ADC_TIMEOUT;
    }

    /* 5. Settings snapshot for this pass, taken just before the op-amp goes on (the spec allows it inside the
     * warm-up; before it is equivalent and keeps the warm-up a pure, RAM-resident timed wait). */
    scan_params_snapshot(&scan_params);

    /* 3. (op-amp kept on for calibration: never in ikarosu.) 4 and 6 (op-amp on, warm-up), the cells and end of
     * pass 1-2 (last decision, op-amp off) run from RAM. */
    unsigned cells = scan_pass_cells(matrix, battery);

    /* End of pass 3: on battery the ADC is disabled. An ADC that stopped answering mid-pass (every cell from some
     * point on invalid) is treated like a timeout before the cells: recovery and a strike. */
    if ((cells & SCAN_CELLS_ADC_DEAD) || (battery && !adc_disable())) {
        scan_adc_needs_recovery = true;
        scan_diag_note_adc_timeout();
        return SCAN_PASS_ADC_TIMEOUT;
    }
    return (cells & SCAN_CELLS_CHANGED) ? SCAN_PASS_CHANGED : SCAN_PASS_SAME;
}

/* ---- Power-source switch and sensor power (hooks for the hybrid module) ------------------------------ */

bool scan_power_prepare_switch(void)
{
    bool ok = adc_disable();
    if (!ok) {
        scan_adc_needs_recovery = true;
    }
    return ok;
}

bool scan_power_finish_switch(bool battery)
{
    /* TIM2 keeps 4 ticks/µs at the new core clock, count preserved. */
    if (scan_timer_running) {
        uint16_t c = tim_now();
        TIM2->PSC = scan_timer_psc(platform_core_clock_hz);
        TIM2->EGR = TIM_EGR_UG; /* load the prescaler now (UG also zeroes the count: put it back) */
        TIM2->CNT = c;
        SCAN_HW_SYNC();
    }
    adc_regs_t *adc = ADC1;
    adc->CFGR2 = (adc->CFGR2 & ~ADC_CFGR2_CKMODE) | (battery ? SCAN_CFGR2_CKMODE_BAT : SCAN_CFGR2_CKMODE_USB);
    adc->CFGR1 = battery ? (adc->CFGR1 | ADC_CFGR1_AUTOFF) : (adc->CFGR1 & ~ADC_CFGR1_AUTOFF);
    SCAN_HW_SYNC();
    scan_on_battery = battery;
    bool ok = true;
    if (!battery || SCAN_BATTERY_ADEN) {
        ok = adc_enable();
    }
    if (!ok) {
        scan_adc_needs_recovery = true;
    }
    return ok;
}

bool scan_battery_pin(void) { return gpio_read(GPIOC, SCAN_PC_POWER_SRC); }

void scan_sensor_off(bool all_pins)
{
    scan_diag_gap();
    if (!adc_disable()) {
        scan_adc_needs_recovery = true;
    }
    if (all_pins) {
        GPIOC->BRR = SCAN_PC_SENSOR_PWR | SCAN_PC_OPAMP | SCAN_PC_DISCHARGE | SCAN_PC_SELA;
        GPIOB->BRR = SCAN_PB_ALL_OFF;
    } else {
        GPIOC->BRR = SCAN_PC_SENSOR_PWR | SCAN_PC_OPAMP;
    }
    SCAN_HW_SYNC();
}

void scan_sensor_on(void)
{
    GPIOC->BSRR = SCAN_PC_SENSOR_PWR;
    SCAN_HW_SYNC();
    if (!(ADC1->CFGR1 & ADC_CFGR1_AUTOFF) && !(ADC1->CR & ADC_CR_ADEN)) {
        ADC1->ISR = ADC_ISR_ADRDY;
        SCAN_HW_SYNC();
        adc_cr_set(ADC_CR_ADEN); /* no wait for ADRDY here: the next pass start waits (bounded) */
    }
}
