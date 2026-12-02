/*
 * The scan task, its TIM2 scan clock and the publishing of row changes to the key task.
 * archived-docs/20261202/spec/ec-scan.md ("Scheduling", "Publishing", "USB power saving", "ADC states"), tasks.md "Scan task
 * loop". FreeRTOS-dependent: not part of the host tests (the logic it uses is, in scan_logic.c).
 *
 * SPDX-License-Identifier: MIT
 */
#include "app.h"
#include "cm0plus.h"
#include "platform.h"
#include "scan.h"
#include "scan_internal.h"
#include "settings_record.h"

uint16_t scan_live[SCAN_ROWS];
static uint16_t published[SCAN_ROWS];
static uint8_t adc_strikes;
static bool power_saving_active;

/* TIM2 state shared with the ISR (written with the TIM2 IRQ disabled). */
static volatile uint16_t tim_period;
static volatile uint8_t tim_divider = 1u;
static volatile uint8_t tim_phase;

/* ---- Weak hooks (hybrid, USB modules) --------------------------------------------------------------- */

__attribute__((weak)) void scan_hook_task_start(void) {}
__attribute__((weak)) bool scan_hook_power_service(void) { return true; }
__attribute__((weak)) bool scan_hook_usb_idle(void) { return false; }
__attribute__((weak)) bool scan_hook_output_bluetooth(void) { return false; }

/* ---- Scan clock (ec-scan.md "Scan timer", "Timer interrupt") --------------------------------------- */

static void timer_init(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_TIM2EN;
    (void)RCC->APB1ENR;
    RCC->APB1RSTR |= RCC_APB1RSTR_TIM2RST;
    RCC->APB1RSTR &= ~RCC_APB1RSTR_TIM2RST;
    TIM2->PSC = scan_timer_psc(platform_core_clock_hz); /* 4 ticks per µs */
    TIM2->ARR = 0xFFFFu;                                /* free-running 16-bit */
    TIM2->CCMR1 = 0u;                                   /* channel 1: compare as a timer only, no output */
    TIM2->EGR = TIM_EGR_UG;
    TIM2->SR = 0u;
    TIM2->CR1 = TIM_CR1_CEN;
    scan_timer_running = true;
}

/* New period: TIM2 interrupt off in the NVIC, period, compare = counter + period, pending cleared, back on. */
static void timer_apply_rate(unsigned index)
{
    nvic_disable(IRQ_TIM2);
    tim_period = scan_period_ticks(index);
    tim_divider = (uint8_t)scan_rate_divider(index);
    tim_phase = 0u;
    TIM2->CCR1 = (uint16_t)(TIM2->CNT + tim_period);
    TIM2->SR = ~TIM_SR_CC1IF;
    TIM2->DIER |= TIM_DIER_CC1IE;
    nvic_setup(IRQ_TIM2, IRQ_PRIO_TIM2); /* priority, clear pending, enable */
    scan_rate_applied = (uint8_t)index;
}

void TIM2_IRQHandler(void)
{
    TIM2->SR = ~TIM_SR_CC1IF; /* rc_w0 */
    TIM2->CCR1 = scan_next_compare((uint16_t)TIM2->CCR1, (uint16_t)TIM2->CNT, tim_period);
    if (++tim_phase >= tim_divider) {
        tim_phase = 0u;
        BaseType_t woken = pdFALSE;
        vTaskNotifyGiveFromISR(scan_task_handle, &woken);
        portYIELD_FROM_ISR(woken);
    }
}

void scan_timer_stop(void)
{
    scan_diag_gap();
    TIM2->DIER &= ~TIM_DIER_CC1IE;
    nvic_disable(IRQ_TIM2);
    TIM2->SR = ~TIM_SR_CC1IF;
    nvic_clear_pending(IRQ_TIM2);
}

void scan_timer_rearm(void)
{
    TIM2->CR1 |= TIM_CR1_CEN;
    timer_apply_rate(scan_effective_rate(scan_on_battery, g_settings.scan_rate));
}

void scan_request_pass(void) { (void)xTaskNotifyGive(scan_task_handle); }

/* ---- Publishing (ec-scan.md "Publishing") --------------------------------------------------------- */

static bool send_row(unsigned row, uint16_t cols, bool first, void *ctx)
{
    (void)ctx;
    row_event_t e = row_event_make(row, cols, first, true);
    return xQueueSend(matrix_queue, &e, 0) == pdTRUE; /* never blocks while scanning */
}

void scan_publish_released(void)
{
    (void)xQueueReset(matrix_queue);
    for (unsigned r = 0; r < SCAN_ROWS; r++) {
        row_event_t e = row_event_make(r, 0u, r == 0u, true);
        (void)xQueueSend(matrix_queue, &e, portMAX_DELAY);
        scan_live[r] = 0u;
        published[r] = 0u;
    }
}

/* ---- Passes with the ADC timeout rule (ec-scan.md "ADC states") ----------------------------------- */

static TickType_t last_pass_tick;
static bool have_last_pass;

static scan_pass_result_t pass_checked(uint16_t *matrix)
{
    /* Off time beyond the 16-bit timer (16.38 ms; scan-rate index 0 is 20 ms): unknown, reads 0xFFFF. */
    if (!have_last_pass || (TickType_t)(xTaskGetTickCount() - last_pass_tick) >= pdMS_TO_TICKS(16)) {
        scan_diag_gap();
    }
    scan_pass_ms = (uint32_t)xTaskGetTickCount(); /* 1 tick = 1 ms: the chatter counters' clock (usb.md 7.5) */
    scan_diag_age_edges(scan_pass_ms);
    scan_pass_result_t r = scan_pass(matrix);
    last_pass_tick = xTaskGetTickCount();
    have_last_pass = true;
    bool timeout = r == SCAN_PASS_ADC_TIMEOUT;
    if (timeout) {
        scan_adc_recover();
    }
    if (scan_adc_strike(&adc_strikes, timeout)) {
        platform_reset_why(PLATFORM_RESET_ADC); /* three passes in a row ended in an ADC timeout */
    }
    return r;
}

bool scan_probe_pass(uint16_t scratch[5])
{
    for (unsigned r = 0; r < SCAN_ROWS; r++) {
        scratch[r] = 0u;
    }
    if (pass_checked(scratch) == SCAN_PASS_ADC_TIMEOUT) {
        return false;
    }
    for (unsigned r = 0; r < SCAN_ROWS; r++) {
        if (scratch[r]) {
            return true;
        }
    }
    return false;
}

/* ---- USB power saving (ec-scan.md "USB power saving") ---------------------------------------------- */

static bool power_saving_applies(void)
{
#if defined(IKAROSU_VARIANT_RECOVERY)
    return !scan_on_battery && g_settings.power_saving && !scan_hook_output_bluetooth() && scan_hook_usb_idle();
#else
    return false; /* main variant: never on USB power (USB wake, usb.md) */
#endif
}

static void power_saving_enter(void)
{
    scan_timer_stop();
    (void)ulTaskNotifyTake(pdTRUE, 0); /* drop pending scan notifications */
    GPIOC->BRR = SCAN_PC_SENSOR_PWR | SCAN_PC_OPAMP;
    scan_diag_gap();
    power_saving_active = true;
}

static void power_saving_leave(void)
{
    GPIOC->BSRR = SCAN_PC_SENSOR_PWR | SCAN_PC_OPAMP;
    vTaskDelay(pdMS_TO_TICKS(10) + 1u); /* >= 10 ms analog settle */
    scan_timer_rearm();
    power_saving_active = false;
}

/* ---- The task (tasks.md "Scan task loop") --------------------------------------------------------- */

void scan_task(void *arg)
{
    (void)arg;
    scan_hook_task_start();
    timer_init();

    for (;;) {
        /* 1. Calibration requests: none can be posted in ikarosu. 2. Hybrid service, clock switch. */
        if (!scan_hook_power_service()) {
            continue;
        }
        if (scan_adc_needs_recovery) {
            scan_adc_recover(); /* a switch-time ADC timeout */
        }

        /* 3. USB power saving: re-checked every 100 ms (a USB resume notifies sooner). */
        if (power_saving_applies()) {
            if (!power_saving_active) {
                power_saving_enter();
            }
            (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
            continue;
        }
        if (power_saving_active) {
            power_saving_leave();
        }

        /* 4. Scan rate. */
        unsigned eff = scan_effective_rate(scan_on_battery, g_settings.scan_rate);
        if (eff != scan_rate_applied) {
            timer_apply_rate(eff);
        }

        /* 5. Raise, then wait for the tick: the wake preempts the USB and key tasks at once. */
        vTaskPrioritySet(NULL, TASK_PRIO_SCAN_ACTIVE);
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        /* 6-7. One pass, then publish changed rows. */
        (void)pass_checked(scan_live);
        (void)scan_publish_rows(scan_live, published, send_row, NULL);

        /* 8. Back to 2 and yield; a notification that came in meanwhile is kept. */
        vTaskPrioritySet(NULL, TASK_PRIO_DEFAULT);
        taskYIELD();
    }
}
