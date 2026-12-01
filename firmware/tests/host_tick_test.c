/*
 * Host test for the RTOS tick across core-clock changes (platform.md "SysTick", hybrid.md 3 and 9.4), compiled with
 * the host compiler and -DPLATFORM_HOST_MODEL.
 *
 * Linked with the real code on both sides of the bug found on hardware (QUESTIONS.md, "RTOS tick 8 times slow"):
 *  - core/FreeRTOSConfig.h, and the tick code of FreeRTOS's ARM_CM0 port (vPortSetupTimerInterrupt, the tickless
 *    limits and vPortSuppressTicksAndSleep), extracted verbatim from third_party/FreeRTOS-Kernel by run_tests.py
 *    into tick_port.inc with only the register addresses and the asm statements redirected to this model;
 *  - platform/clock.c (the 32 MHz tree), hybrid/hybrid_hw.c (hyb_clock_switch, hyb_stop, rrec_now),
 *    hybrid/hybrid_logic.c (the LED overrides) and hybrid/radio_record.c (the request log).
 *
 * The model is the hardware's, not the firmware's idea of it: HCLK comes from the RCC registers (timing.c's
 * hclk_from_rcc), and SysTick counts HCLK with CLKSOURCE = 1 and HCLK / 8 with CLKSOURCE = 0 (RM0376 clock tree).
 * Simulated time is kept in picoseconds of real time.
 *
 * Checks: SysTick reload, CLKSOURCE and the tickless limits at boot (32 MHz), after the switch to 4 MHz, after the
 * switch back, and after a STOP exit on battery; 1000 ticks per simulated second at each clock; tickless sleeps of
 * 100 ticks and the 4 MHz maximum (4,194); the pairing blink (250 ms) measured in simulated time; request-log
 * timestamps 10 s and 15 s apart; the power button's long (2 s) and short presses and the soft-OFF wake in real time.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "cm0plus.h"
#include "hybrid_hw.h"
#include "hybrid_link.h"
#include "hybrid_logic.h"
#include "platform.h"
#include "radio_record.h"
#include "scan.h"
#include "stm32l072_regs.h"
#include "timing.h"

#include "FreeRTOSConfig.h"

static int failures, checks;
#define CHECK(cond, ...)                                \
    do {                                                \
        checks++;                                       \
        if (!(cond)) {                                  \
            failures++;                                 \
            printf("FAIL %s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                        \
            printf("\n");                               \
        }                                               \
    } while (0)

/* ---- sparse register memory ------------------------------------------------------------------------------- */

#define PAGE 0x400u
static struct {
    uintptr_t base;
    uint8_t *p;
} pages[64];
static unsigned npages;

static uint8_t *raw(uintptr_t a)
{
    uintptr_t base = a & ~(uintptr_t)(PAGE - 1u);
    for (unsigned i = 0; i < npages; i++) {
        if (pages[i].base == base) {
            return pages[i].p + (a - base);
        }
    }
    if (npages == sizeof pages / sizeof pages[0]) {
        fprintf(stderr, "register model: too many pages\n");
        abort();
    }
    pages[npages].base = base;
    pages[npages].p = calloc(1, PAGE);
    return pages[npages++].p + (a - base);
}

static uint32_t *reg(uintptr_t a) { return (uint32_t *)(void *)raw(a); }

#define ST_CSR  0xE000E010u
#define ST_RVR  0xE000E014u
#define ST_CVR  0xE000E018u
#define SCB_ICSR_ADDR 0xE000ED04u
#define LPTIM_CNT_ADDR (LPTIM1_BASE + 0x1Cu)
/* PERIPH() asks host_mem for a peripheral's base and the field offset is added afterwards: firmware accesses to
 * LPTIM1->CNT and SCB->ICSR arrive as their peripheral base, the port's (direct addresses) as the register. */
#define SCB_BASE_ADDR 0xE000ED00u
#define GPIOC_IDR_ADDR (GPIOC_BASE + 0x10u)

/* ---- clock and SysTick model ------------------------------------------------------------------------------ */

static uint64_t now_ps;     /* real time */
static uint32_t ticks;      /* the RTOS tick count (xTaskIncrementTick + vTaskStepTick) */
static uint32_t primask;
static bool st_pending;     /* SysTick exception pending */
static bool st_countflag;   /* SYST_CSR.COUNTFLAG as the hardware holds it */
static bool st_csr_out;     /* CSR handed out by host_mem: was that access a read or a write? */
static uint32_t st_csr_pub; /* the value handed out */

/* ARMv6-M: reading SYST_CSR clears COUNTFLAG, writing it does not. host_mem can't see which access it served, so
 * the stored value tells afterwards: unchanged = a read (flag consumed), changed = a write (flag kept). */
static void csr_settle(void)
{
    if (st_csr_out) {
        uint32_t *csr = (uint32_t *)(void *)raw(ST_CSR);
        if (*csr == st_csr_pub) {
            st_countflag = false;
        }
        *csr &= ~SYST_CSR_COUNTFLAG;
        st_csr_out = false;
    }
}
static uint32_t st_cvr_pub; /* CVR as the model last left it: a different value means software wrote it */
static uint32_t st_prescale;

static uint32_t hclk(void) { return hclk_from_rcc(*reg(RCC_BASE + 0x00u), *reg(RCC_BASE + 0x0Cu), *reg(RCC_BASE + 0x04u)); }

static void tick_handler(void) { ticks++; } /* xPortSysTickHandler -> xTaskIncrementTick (or pended ticks) */

/* SCB_ICSR: PENDSTSET reads the SysTick pending state; a write with PENDSTCLR clears it (seen at the next sync). */
static void icsr_sync(void)
{
    uint32_t *icsr = reg(SCB_ICSR_ADDR);
    if (*icsr & SCB_ICSR_PENDSTCLR) {
        st_pending = false;
    }
    *icsr = st_pending ? SCB_ICSR_PENDSTSET : 0u;
}

static void deliver(void)
{
    icsr_sync();
    if (st_pending && !primask) {
        st_pending = false;
        tick_handler();
    }
}

void cpu_irq_disable(void) { primask = 1u; }
void cpu_irq_enable(void)
{
    primask = 0u;
    deliver();
}
uint32_t cpu_primask_get(void) { return primask; }
void cpu_primask_set(uint32_t v)
{
    primask = v & 1u;
    deliver();
}

static void systick_sync(void)
{
    csr_settle();
    uint32_t *cvr = reg(ST_CVR);
    if (*cvr != st_cvr_pub) { /* any write clears the counter and COUNTFLAG */
        *cvr = 0u;
        st_countflag = false;
    }
    st_cvr_pub = *cvr;
    icsr_sync();
}

/* `n` edges of SysTick's input clock. */
static void systick_edges(uint64_t n)
{
    uint32_t csr = *reg(ST_CSR), *cvr = reg(ST_CVR), rvr = *reg(ST_RVR) & 0xFFFFFFu;
    if (!(csr & SYST_CSR_ENABLE)) {
        return;
    }
    while (n) {
        if (*cvr == 0u) {
            *cvr = rvr; /* reload, no event */
            n--;
            continue;
        }
        uint64_t d = n < *cvr ? n : *cvr;
        *cvr -= (uint32_t)d;
        n -= d;
        if (*cvr == 0u) {
            st_countflag = true;
            if (csr & SYST_CSR_TICKINT) {
                if (primask) {
                    st_pending = true;
                } else {
                    tick_handler();
                }
            }
        }
    }
    st_cvr_pub = *cvr;
}

/* `n` processor cycles at the current HCLK. */
static void run_cycles(uint64_t n)
{
    uint32_t hz = hclk();
    systick_sync();
    now_ps += n * (1000000000000ull / hz);
    if (*reg(ST_CSR) & SYST_CSR_CLKSOURCE) {
        systick_edges(n);
    } else { /* STM32L0: SysTick's external clock is HCLK / 8 */
        uint64_t total = st_prescale + n;
        st_prescale = (uint32_t)(total % 8u);
        systick_edges(total / 8u);
    }
}

/* Processor cycles in 1 ms at HCLK, run in 1 ms steps (interrupts delivered as they come). */
static void run_ms(uint32_t ms)
{
    for (uint32_t i = 0; i < ms; i++) {
        run_cycles(hclk() / 1000u);
    }
}

/* WFI with interrupts masked (tickless idle): sleep until SysTick's next event. */
static void sleep_until_systick(void)
{
    systick_sync();
    uint32_t csr = *reg(ST_CSR), cvr = *reg(ST_CVR), rvr = *reg(ST_RVR) & 0xFFFFFFu;
    if (!(csr & SYST_CSR_ENABLE) || !(csr & SYST_CSR_TICKINT)) {
        fprintf(stderr, "WFI with no SysTick interrupt: would sleep forever\n");
        abort();
    }
    uint64_t edges = cvr == 0u ? (uint64_t)rvr + 1u : cvr;
    uint64_t cycles = (csr & SYST_CSR_CLKSOURCE) ? edges : edges * 8u - st_prescale;
    run_cycles(cycles);
}

/* ---- LPTIM1, PC5, PC13 for STOP -------------------------------------------------------------------------- */

static uint32_t lptim_accesses, lptim_total;
static uint32_t btn_from = 0xFFFFFFFFu, btn_len;

static void pins_update(void)
{
    uint32_t *idr = reg(GPIOC_IDR_ADDR);
    bool pressed = lptim_total >= btn_from && lptim_total < btn_from + btn_len;
    *idr = (1u << HYB_PC_POWER_SRC) | (pressed ? 0u : (1u << HYB_PC_BUTTON)); /* battery; PC5 low = pressed */
}

void *host_mem(uintptr_t a)
{
    if (a == ST_CSR) { /* COUNTFLAG: visible to the next read, cleared by it */
        uint32_t *csr = reg(ST_CSR);
        csr_settle();
        *csr = (*csr & ~SYST_CSR_COUNTFLAG) | (st_countflag ? SYST_CSR_COUNTFLAG : 0u);
        st_csr_pub = *csr;
        st_csr_out = true;
    } else if (a == SCB_ICSR_ADDR || a == SCB_BASE_ADDR) {
        icsr_sync();
    } else if (a == LPTIM1_BASE) {
        /* The counter moves at every third LPTIM1 access: lptim_count's two reads then agree within two tries
         * whatever other LPTIM1 accesses come in between, and every poll sees time pass. */
        *reg(LPTIM1_BASE) |= LPTIM_ISR_ARROK; /* ISR: the auto-reload write lands at once */
        if (lptim_accesses++ % 3u == 0u) {
            lptim_total++;
            *reg(LPTIM_CNT_ADDR) = lptim_total % (HYB_LPTIM_ARR + 1u);
            pins_update();
        }
    }
    return raw(a);
}

void host_model_step(void)
{
    uint32_t *cr = reg(RCC_BASE + 0x00u), *cfgr = reg(RCC_BASE + 0x0Cu), *crrcr = reg(RCC_BASE + 0x08u),
             *csr = reg(RCC_BASE + 0x50u);
    uint32_t c = *cr;
    c = (c & ~RCC_CR_HSI16RDYF) | ((c & RCC_CR_HSI16ON) ? RCC_CR_HSI16RDYF : 0u);
    c = (c & ~RCC_CR_PLLRDY) | ((c & RCC_CR_PLLON) ? RCC_CR_PLLRDY : 0u);
    c = (c & ~RCC_CR_HSI16DIVF) | ((c & RCC_CR_HSI16DIVEN) ? RCC_CR_HSI16DIVF : 0u);
    *cr = c;
    *crrcr = (*crrcr & ~RCC_CRRCR_HSI48RDY) | ((*crrcr & RCC_CRRCR_HSI48ON) ? RCC_CRRCR_HSI48RDY : 0u);
    *cfgr = (*cfgr & ~RCC_CFGR_SWS) | ((*cfgr & RCC_CFGR_SW) << RCC_CFGR_SWS_Pos);
    *csr = (*csr & ~RCC_CSR_LSIRDY) | ((*csr & RCC_CSR_LSION) ? RCC_CSR_LSIRDY : 0u);
}

/* ---- the FreeRTOS port's tick code (extracted by run_tests.py) ------------------------------------------- */

#define PRIVILEGED_DATA
#define PRIVILEGED_FUNCTION
typedef enum { eAbortSleep = 0, eStandardSleep } eSleepModeStatus;
static eSleepModeStatus eTaskConfirmSleepModeStatus(void) { return eStandardSleep; }
static void vTaskStepTick(TickType_t n) { ticks += n; }
#define configPRE_SLEEP_PROCESSING(x)  ((void)(x))
#define configPOST_SLEEP_PROCESSING(x) ((void)(x))

static void host_asm(const char *insn)
{
    if (!strcmp(insn, "cpsid i")) {
        cpu_irq_disable();
    } else if (!strcmp(insn, "cpsie i")) {
        cpu_irq_enable();
    } else if (!strcmp(insn, "wfi")) {
        sleep_until_systick();
    } /* dsb, isb: nothing to model */
}

void vPortSetupTimerInterrupt(void);
void vPortSuppressTicksAndSleep(TickType_t xExpectedIdleTime);

#include "tick_port.inc"

/* ---- stubs: RTOS, scan module, platform -------------------------------------------------------------------- */

TaskHandle_t scan_task_handle;
TickType_t xTaskGetTickCount(void) { return ticks; }
TickType_t xTaskGetTickCountFromISR(void) { return ticks; }
void vTaskNotifyGiveFromISR(TaskHandle_t t, BaseType_t *w) { (void)t; (void)w; }

static uint32_t finish_core_hz, finish_hclk;
static int finish_calls;
bool scan_power_prepare_switch(void) { return true; }
bool scan_power_finish_switch(bool battery)
{
    (void)battery;
    finish_calls++;
    finish_core_hz = platform_core_clock_hz; /* what the TIM2 prescaler and ADC clock are computed from */
    finish_hclk = hclk();
    return true;
}
void scan_timer_stop(void) {}

void platform_reset_why(uint8_t why)
{
    fprintf(stderr, "unexpected reset (why %u)\n", why);
    exit(1);
}
void platform_reset(void) { platform_reset_why(PLATFORM_RESET_OTHER); }

/* ---- checks ----------------------------------------------------------------------------------------------- */

static void check_tick_setup(uint32_t hz, const char *when)
{
    uint32_t per_tick = hz / 1000u;
    CHECK(platform_core_clock_hz == hz && hclk() == hz, "%s: core clock %u, HCLK %u, want %u", when,
          (unsigned)platform_core_clock_hz, (unsigned)hclk(), (unsigned)hz);
    CHECK((*reg(ST_CSR) & 7u) == (SYST_CSR_CLKSOURCE | SYST_CSR_TICKINT | SYST_CSR_ENABLE),
          "%s: SYST_CSR = %#x, want processor clock, TICKINT, ENABLE", when, (unsigned)(*reg(ST_CSR) & 7u));
    CHECK(*reg(ST_RVR) == per_tick - 1u, "%s: SysTick reload %u, want %u", when, (unsigned)*reg(ST_RVR),
          (unsigned)(per_tick - 1u));
    CHECK(ulTimerCountsForOneTick == per_tick, "%s: counts per tick %u, want %u", when,
          (unsigned)ulTimerCountsForOneTick, (unsigned)per_tick);
    CHECK(xMaximumPossibleSuppressedTicks == 0xFFFFFFu / per_tick, "%s: tickless limit %u, want %u", when,
          (unsigned)xMaximumPossibleSuppressedTicks, (unsigned)(0xFFFFFFu / per_tick));
    CHECK(ulStoppedTimerCompensation == 94u, "%s: stopped-timer compensation %u, want 94", when,
          (unsigned)ulStoppedTimerCompensation);
    CHECK(primask == 0u, "%s: interrupts unmasked again", when);
}

static void check_ticks_per_second(const char *when)
{
    uint32_t t0 = ticks;
    uint64_t p0 = now_ps;
    run_ms(1000u);
    uint32_t d = ticks - t0;
    CHECK(d >= 999u && d <= 1001u, "%s: %u ticks in %.1f ms of real time, want 1000", when, (unsigned)d,
          (double)(now_ps - p0) / 1e9);
}

static void check_tickless(uint32_t want_ticks, TickType_t ask, const char *when)
{
    uint32_t t0 = ticks;
    uint64_t p0 = now_ps;
    vPortSuppressTicksAndSleep(ask);
    uint32_t d = ticks - t0;
    double ms = (double)(now_ps - p0) / 1e9;
    CHECK(d == want_ticks, "%s: tickless sleep advanced %u ticks, want %u", when, (unsigned)d, (unsigned)want_ticks);
    CHECK(ms > want_ticks - 1.5 && ms < want_ticks + 1.5, "%s: tickless sleep took %.2f ms, want %u", when, ms,
          (unsigned)want_ticks);
    CHECK(primask == 0u && (*reg(ST_CSR) & 7u) == 7u && *reg(ST_RVR) == ulTimerCountsForOneTick - 1u,
          "%s: SysTick back to the 1 ms reload after tickless sleep", when);
    check_ticks_per_second(when);
}

/* The pairing blink (hybrid.md 10: 250 ms while advertising), as the LED refresh reads it, in simulated time. */
static void check_blink(const char *when)
{
    hyb_led_in_t in;
    memset(&in, 0, sizeof in);
    in.flags = HYB_FLAG_PAIRING;
    in.pairing = in.pairing_active = true;
    in.level = 100u;
    in.now = xTaskGetTickCount();
    bool last = false;
    (void)hyb_led_override(&in, 0u, &last); /* only rising edges seen from here count */
    uint64_t rises[4];
    unsigned n = 0;
    bool overridden = true;
    for (unsigned step = 0; step < 12000u && n < 4u; step++) { /* 100 µs steps, up to 1.2 s */
        run_cycles(hclk() / 10000u);
        in.now = xTaskGetTickCount();
        bool on = false;
        overridden &= hyb_led_override(&in, 0u, &on);
        if (on && !last) {
            rises[n++] = now_ps;
        }
        last = on;
    }
    CHECK(overridden, "%s: pairing overrides LED 0 throughout", when);
    CHECK(n == 4u, "%s: %u blinks seen in 1.2 s, want 4 or more", when, n);
    for (unsigned i = 1; i < n; i++) {
        double ms = (double)(rises[i] - rises[i - 1]) / 1e9;
        CHECK(ms > 249.0 && ms < 251.0, "%s: blink period %.2f ms of real time, want 250", when, ms);
    }
}

/* Request-log timestamps (usb.md 7.5 sub 0x06: ms since boot / 256) across real waits of 10 s and 15 s. */
static void check_request_log(const char *when)
{
    rrec_clear(rrec_now());
    rlog_put(RLOG_KEY_PROFILE, 2u, rrec_now());
    run_ms(10000u);
    rlog_put(RLOG_KEY_PROFILE, 3u, rrec_now());
    run_ms(15000u);
    rlog_put(RLOG_KEY_PROFILE, 4u, rrec_now());
    uint8_t out[RLOG_SIZE];
    rlog_read(out);
    CHECK(out[0] == 3u && out[4] == RLOG_KEY_PROFILE && out[5] == 2u && out[11] == 4u,
          "%s: three entries, oldest first", when);
    unsigned d1 = (uint8_t)(out[9] - out[6]), d2 = (uint8_t)(out[12] - out[9]);
    CHECK(d1 >= 38u && d1 <= 40u, "%s: 10 s apart logged as %u x 256 ms, want 39", when, d1);
    CHECK(d2 >= 58u && d2 <= 60u, "%s: 15 s apart logged as %u x 256 ms, want 58-59", when, d2);
}

/* The power button in the ON state (hybrid.md 12) polled once per 1 ms pass with now = the tick count: the long
 * press (power OFF by default) fires after 2000 ms of real time, a 300 ms press is a short one, and a 1.2 s press
 * is neither (the hardware symptom: with the tick 8 times slow, a 2-3 s hold was still "short" or nothing). The
 * soft-OFF button (8.4, in ms) wakes on release after >= 1 s of real time. */
static void check_button(const char *when)
{
    hyb_btn_t b;
    memset(&b, 0, sizeof b);
    bool wake;
    uint64_t p0 = now_ps;
    double long_ms = -1.0;
    for (unsigned ms = 0; ms < 3000u; ms++) {
        run_ms(1u);
        if (hyb_btn_poll(&b, true, xTaskGetTickCount(), &wake) == HYB_BTN_LONG && long_ms < 0.0) {
            long_ms = (double)(now_ps - p0) / 1e9;
        }
    }
    (void)hyb_btn_poll(&b, false, xTaskGetTickCount(), &wake);
    CHECK(long_ms > 1998.0 && long_ms < 2003.0, "%s: long press fired after %.1f ms of real time, want 2000", when,
          long_ms);

    static const struct { unsigned hold_ms; hyb_btn_event_t want; } presses[] = {
        {300u, HYB_BTN_SHORT}, {1200u, HYB_BTN_RELEASE_100}};
    for (unsigned i = 0; i < 2u; i++) {
        memset(&b, 0, sizeof b);
        hyb_btn_event_t ev = HYB_BTN_NONE, last = HYB_BTN_NONE;
        for (unsigned ms = 0; ms < presses[i].hold_ms; ms++) {
            run_ms(1u);
            ev = hyb_btn_poll(&b, true, xTaskGetTickCount(), &wake);
            if (ev != HYB_BTN_NONE) {
                last = ev;
            }
        }
        run_ms(1u);
        ev = hyb_btn_poll(&b, false, xTaskGetTickCount(), &wake);
        CHECK(last == HYB_BTN_NONE && ev == presses[i].want, "%s: %u ms press gave event %d, want %d", when,
              presses[i].hold_ms, (int)ev, (int)presses[i].want);
    }

    hyb_offbtn_t o;
    hyb_offbtn_start(&o);
    o.state = HYB_OFF_IDLE;
    p0 = now_ps;
    double wake_ms = -1.0;
    for (unsigned ms = 0; ms < 1300u && wake_ms < 0.0; ms++) {
        run_ms(1u);
        bool pressed = (now_ps - p0) < 1100000000000ull; /* 1.1 s of real time */
        if (hyb_offbtn_poll(&o, &HYB_OFFBTN_MS, pressed, xTaskGetTickCount()) == HYB_OFFBTN_WAKE) {
            wake_ms = (double)(now_ps - p0) / 1e9;
        }
    }
    CHECK(wake_ms > 1099.0 && wake_ms < 1103.0, "%s: soft-OFF wake on release after 1.1 s (at %.1f ms)", when, wake_ms);
}

static void check_switch(bool battery, uint32_t hz, const char *when)
{
    finish_calls = 0;
    hyb_clock_switch(battery);
    CHECK(finish_calls == 1 && finish_core_hz == hz && finish_hclk == hz,
          "%s: scan hooks see the new clock (core %u, HCLK %u)", when, (unsigned)finish_core_hz,
          (unsigned)finish_hclk);
    check_tick_setup(hz, when);
}

int main(void)
{
    /* Boot: the 32 MHz tree with interrupts masked, then the scheduler's SysTick start. */
    primask = 1u;
    platform_clock_init_usb_tree();
    vPortSetupTimerInterrupt();
    primask = 0u;
    check_tick_setup(32000000u, "boot (32 MHz)");
    check_ticks_per_second("boot (32 MHz)");
    check_tickless(100u, 100u, "32 MHz");
    check_tickless(524u, 5000u, "32 MHz, longest sleep");
    check_blink("32 MHz");

    check_switch(true, 4000000u, "USB -> battery (4 MHz)");
    check_ticks_per_second("battery (4 MHz)");
    check_tickless(100u, 100u, "4 MHz");
    check_tickless(4194u, 10000u, "4 MHz, longest sleep");
    check_blink("4 MHz");
    check_request_log("4 MHz");
    check_button("4 MHz");

    check_switch(false, 32000000u, "battery -> USB (32 MHz)");
    check_ticks_per_second("USB again (32 MHz)");
    check_tickless(100u, 100u, "32 MHz again");
    check_blink("32 MHz again");
    check_request_log("32 MHz again");
    check_button("32 MHz again");

    /* STOP on battery (hybrid.md 9): HSI16 inside, the saved 4 MHz PLL clock and its SysTick after the exit. */
    check_switch(true, 4000000u, "USB -> battery before STOP");
    btn_from = lptim_total + 50u; /* after the STOP entry's few LPTIM1 accesses */
    btn_len = HYB_OFFBTN_TICKS.wake + 5u; /* a press long enough to wake, short of the warning */
    pins_update();
    bool wake = hyb_stop(false, false);
    CHECK(wake, "STOP: the button press wakes");
    check_tick_setup(4000000u, "after STOP (4 MHz)");
    check_ticks_per_second("after STOP (4 MHz)");
    check_tickless(100u, 100u, "after STOP");
    check_blink("after STOP");
    check_request_log("after STOP");
    check_button("after STOP");

    printf("host tick tests: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
