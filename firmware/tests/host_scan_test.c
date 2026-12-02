/*
 * Host tests for the EC scan module (firmware/scan), compiled with the host compiler and PLATFORM_HOST_MODEL.
 * Register accesses land in a model (host_mem) that host_model_step() advances like the hardware: GPIO
 * BSRR/BRR into ODR, a 4 MHz TIM2 counter (one tick per step), and an ADC (enable, disable, calibration,
 * conversions that return a per-cell reading chosen by the test, fault injection).
 *
 * Covers the test vectors of archived-docs/20261202/spec/ec-scan.md (tables, scan order, multiplexer writes, timer compare,
 * divider, publishing, invalid samples, oversampling, timing minimums, interrupt masking, ADC timeouts and
 * the 3-strike rule), calibration.md (factory rule, rest learning, classic fallback, no rapid trigger) and
 * eeprom.md (record CRC, load rules, the built records, writable check).
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cm0plus.h"
#include "pfu_diag.h"
#include "radio_record.h"
#include "platform.h"
#include "scan.h"
#include "scan_internal.h"
#include "settings_record.h"
#include "stm32l072_regs.h"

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

/* ---- Platform stubs ------------------------------------------------------------------------------- */

volatile uint32_t platform_core_clock_hz = PLATFORM_CORE_CLOCK_USB_HZ;
static int delay_calls;
static uint32_t delay_last_us;
void platform_delay_us_at(uint32_t hz, uint32_t us)
{
    (void)hz;
    delay_calls++;
    delay_last_us = us;
}
void platform_reset(void)
{
    printf("unexpected platform_reset\n");
    exit(2);
}

/* The radio record (hybrid/radio_record.c, linked for sub 0x05): its clock. */
static uint32_t rrec_clock;
uint32_t rrec_now(void) { return rrec_clock; }

static uint32_t primask;
void cpu_irq_disable(void) { primask = 1u; }
void cpu_irq_enable(void) { primask = 0u; }
uint32_t cpu_primask_get(void) { return primask; }
void cpu_primask_set(uint32_t v) { primask = v & 1u; }

/* ---- Register model --------------------------------------------------------------------------------- */

static struct {
    rcc_regs_t rcc;
    gpio_regs_t gpio[4];
    adc_regs_t adc;
    uint32_t adc_ccr;
    tim_regs_t tim2;
    uint8_t eeprom[DATA_EEPROM_SIZE];
} m;

/* The packed per-key state (scan_internal.h): T (0 = none), the rest-sample count. */
#define KEY_T(i) ((scan_key_st[i] & SCAN_KEY_TSET) ? scan_key_val[i] : 0u)
#define KEY_N(i) (scan_key_st[i] & SCAN_KEY_NMASK)

void rtos_stack_marks(uint8_t out[PFU_DIAG_STACKS_LEN]) { memset(out, 0, PFU_DIAG_STACKS_LEN); }

void *host_mem(uintptr_t a)
{
    struct { uintptr_t base; void *p; size_t size; } map[] = {
        {RCC_BASE, &m.rcc, sizeof m.rcc},
        {GPIOA_BASE, &m.gpio[0], sizeof m.gpio[0]},
        {GPIOB_BASE, &m.gpio[1], sizeof m.gpio[1]},
        {GPIOC_BASE, &m.gpio[2], sizeof m.gpio[2]},
        {GPIOD_BASE, &m.gpio[3], sizeof m.gpio[3]},
        {ADC1_BASE, &m.adc, sizeof m.adc},
        {ADC_COMMON_BASE, &m.adc_ccr, 4},
        {TIM2_BASE, &m.tim2, sizeof m.tim2},
        {DATA_EEPROM_BASE, m.eeprom, sizeof m.eeprom},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) {
        if (a >= map[i].base && a < map[i].base + map[i].size) {
            return (uint8_t *)map[i].p + (a - map[i].base);
        }
    }
    fprintf(stderr, "unmodelled register access at 0x%08lx\n", (unsigned long)a);
    abort();
}

/* Published register values carry a marker bit the code never writes, so a write is always detected. */
#define CR_MARK  (1u << 16)  /* ADC_CR reserved bit */
#define ISR_MARK (1u << 31)  /* ADC_ISR reserved bit */

static uint32_t cr_hw, isr_hw;
static int cal_left, en_left, dis_left, conv_left;
static uint16_t reading[SCAN_COLS][SCAN_ROWS];
static bool battery_mode_expected;

/* Fault injection */
static bool stuck_adrdy, stuck_adstp;
static int eoc_fail_col = -1, eoc_fail_row = -1;

/* Observations */
typedef struct {
    uint8_t col, row, addr, sela, selb;
    uint16_t t;
} strobe_t;
static strobe_t strobes[200];
static unsigned n_strobes, n_conversions, n_adstart_aden0, timing_errors, mask_errors, select_errors;
static unsigned cur_col = 99, cur_row = 99;
static bool strobing;
static uint16_t t_dis_on, t_ref_release, t_strobe;
static uint16_t min_discharge = 0xFFFF, min_settle = 0xFFFF;

static uint16_t now(void) { return (uint16_t)m.tim2.CNT; }

/* Op-amp warm-up observations (ec-scan.md test vector 9): per pass, PC7-high write -> first multiplexer address
 * write. A simulated interrupt can be injected `irq_at` steps after the PC7 write, lasting `irq_ticks`. */
static bool warm_wait;            /* PC7 written high, column-0 address not yet written */
static uint16_t warm_t_on, warm_steps;
static unsigned warm_passes, warm_irq_masked, warm_strobed;
static uint16_t warm_min_seen = 0xFFFF, warm_max_seen;
static int irq_at = -1;
static uint16_t irq_ticks;

static void warm_observe(void)
{
    uint32_t wb = m.gpio[1].BSRR, wc = m.gpio[2].BSRR;
    if (wc & SCAN_PC_OPAMP) {
        warm_wait = true;
        warm_t_on = now();
        warm_steps = 0;
        return;
    }
    if (!warm_wait) {
        return;
    }
    if (wb & (SCAN_MUX_ADDR_MASK | (SCAN_MUX_ADDR_MASK << 16))) { /* the column-0 address write */
        uint16_t d = (uint16_t)(now() - warm_t_on);
        warm_wait = false;
        warm_passes++;
        if (d < warm_min_seen) {
            warm_min_seen = d;
        }
        if (d > warm_max_seen) {
            warm_max_seen = d;
        }
        return;
    }
    if (primask) {
        warm_irq_masked++; /* interrupts must stay enabled during the warm-up */
    }
    if (irq_at >= 0 && warm_steps == (uint16_t)irq_at) {
        m.tim2.CNT = (m.tim2.CNT + irq_ticks) & 0xFFFFu; /* an interrupt handler ran here */
    }
    warm_steps++;
}

static void warm_reset(void)
{
    warm_wait = false;
    warm_passes = warm_irq_masked = warm_strobed = 0;
    warm_min_seen = 0xFFFF;
    warm_max_seen = 0;
}

static void gpio_apply(gpio_regs_t *g)
{
    if (g->BSRR) {
        uint32_t v = g->BSRR;
        g->ODR = (g->ODR & ~(v >> 16)) | (v & 0xFFFFu);
        g->BSRR = 0;
    }
    if (g->BRR) {
        g->ODR &= ~(g->BRR & 0xFFFFu);
        g->BRR = 0;
    }
}

static void adc_reset_model(void)
{
    cr_hw = isr_hw = 0;
    cal_left = en_left = dis_left = conv_left = 0;
    m.adc.CR = CR_MARK;
    m.adc.ISR = ISR_MARK;
}

void host_model_step(void)
{
    m.tim2.CNT = (m.tim2.CNT + 1u) & 0xFFFFu;
    uint16_t t = now();

    /* ADC clock gated: the ADC is reset. */
    if (!(m.rcc.APB2ENR & RCC_APB2ENR_ADCEN)) {
        adc_reset_model();
    }

    warm_observe();
    uint32_t ob = m.gpio[1].ODR, oc = m.gpio[2].ODR;
    for (int i = 0; i < 4; i++) {
        gpio_apply(&m.gpio[i]);
    }
    uint32_t nb = m.gpio[1].ODR, nc = m.gpio[2].ODR;

    if ((ob ^ nb) & SCAN_MUX_ADDR_MASK) {
        t_ref_release = t; /* the multiplexer address write is the battery discharge reference */
    }
    if (!(oc & SCAN_PC_DISCHARGE) && (nc & SCAN_PC_DISCHARGE)) {
        t_dis_on = t;
        if (primask) {
            mask_errors++; /* the previous cell's decision runs with interrupts on */
        }
    }
    if ((oc & SCAN_PC_DISCHARGE) && !(nc & SCAN_PC_DISCHARGE)) {
        uint16_t d = battery_mode_expected ? (uint16_t)(t - t_ref_release) : (uint16_t)(t - t_dis_on);
        uint16_t need = battery_mode_expected ? SCAN_BAT_DISCHARGE_TICKS : SCAN_USB_DISCHARGE_TICKS;
        if (d < need) {
            timing_errors++;
        }
        if (d < min_discharge) {
            min_discharge = d;
        }
        if (!primask) {
            mask_errors++;
        }
    }
    uint32_t fall = ob & ~nb & SCAN_ROW_PINS_MASK, rise = ~ob & nb & SCAN_ROW_PINS_MASK;
    if (fall) {
        unsigned row = 99;
        for (unsigned r = 0; r < SCAN_ROWS; r++) {
            if (fall == scan_row_mask[r]) {
                row = r;
            }
        }
        unsigned addr = (nb >> SCAN_MUX_ADDR_POS) & 7u;
        unsigned sela = (nc >> 6) & 1u, selb = (nb >> 15) & 1u;
        if (sela == selb) {
            select_errors++;
        }
        cur_row = row;
        cur_col = addr + (selb ? 8u : 0u);
        if (n_strobes < 200) {
            strobes[n_strobes] = (strobe_t){(uint8_t)cur_col, (uint8_t)row, (uint8_t)addr, (uint8_t)sela,
                                            (uint8_t)selb, t};
        }
        n_strobes++;
        if (warm_wait) {
            warm_strobed++; /* a cell strobed before the column-0 address write */
        }
        strobing = true;
        t_strobe = t;
        if (!primask || (nc & SCAN_PC_DISCHARGE) || row == 99) {
            mask_errors++;
        }
    }
    if (rise) {
        strobing = false;
        t_ref_release = t;
        if (!battery_mode_expected && !primask) {
            mask_errors++; /* USB: masked until the row is released */
        }
    }

    /* ADC */
    if (m.adc.ISR != (isr_hw | ISR_MARK)) {
        isr_hw &= ~m.adc.ISR; /* write 1 to clear */
    }
    if (m.adc.CR != (cr_hw | CR_MARK)) {
        uint32_t w = m.adc.CR;
        cr_hw = (cr_hw & ~ADC_CR_ADVREGEN) | (w & ADC_CR_ADVREGEN);
        if (w & ADC_CR_ADCAL) {
            cr_hw |= ADC_CR_ADCAL;
            cal_left = 3;
        }
        if ((w & ADC_CR_ADEN) && !(cr_hw & ADC_CR_ADEN)) {
            cr_hw |= ADC_CR_ADEN;
            en_left = 3;
        }
        if ((w & ADC_CR_ADDIS) && (cr_hw & ADC_CR_ADEN)) {
            cr_hw |= ADC_CR_ADDIS;
            dis_left = 2;
        }
        if (w & ADC_CR_ADSTART) {
            if (!(cr_hw & ADC_CR_ADEN)) {
                n_adstart_aden0++;
                if (!(m.adc.CFGR1 & ADC_CFGR1_AUTOFF)) {
                    timing_errors++; /* never without AUTOFF */
                }
            }
            if (!strobing) {
                timing_errors++;
            }
            uint16_t s = (uint16_t)(t - t_strobe);
            uint16_t need = battery_mode_expected ? SCAN_BAT_SETTLE_TICKS : SCAN_USB_SETTLE_TICKS;
            if (s < need) {
                timing_errors++;
            }
            if (s < min_settle) {
                min_settle = s;
            }
            cr_hw |= ADC_CR_ADSTART;
            conv_left = 3;
            n_conversions++;
        }
    }
    if (cal_left && !--cal_left) {
        cr_hw &= ~ADC_CR_ADCAL;
    }
    if (en_left && !--en_left && !stuck_adrdy) {
        isr_hw |= ADC_ISR_ADRDY;
    }
    if (dis_left && !--dis_left) {
        cr_hw &= ~(ADC_CR_ADEN | ADC_CR_ADDIS);
    }
    if (conv_left && !--conv_left) {
        if (battery_mode_expected && primask) {
            mask_errors++; /* battery: interrupts restored right after ADSTART, during the conversion */
        }
        cr_hw &= ~ADC_CR_ADSTART;
        if (!((int)cur_col == eoc_fail_col && (int)cur_row == eoc_fail_row)) {
            isr_hw |= ADC_ISR_EOC;
            m.adc.DR = cur_col < SCAN_COLS && cur_row < SCAN_ROWS ? reading[cur_col][cur_row] : 0xFFFFu;
        }
    }
    if (stuck_adstp) {
        cr_hw |= ADC_CR_ADSTP;
    } else {
        cr_hw &= ~ADC_CR_ADSTP;
    }
    m.adc.CR = cr_hw | CR_MARK;
    m.adc.ISR = isr_hw | ISR_MARK;
}

static void obs_reset(void)
{
    n_strobes = n_conversions = n_adstart_aden0 = timing_errors = mask_errors = select_errors = 0;
    min_discharge = min_settle = 0xFFFF;
}

static void set_all_readings(uint16_t v)
{
    for (unsigned c = 0; c < SCAN_COLS; c++) {
        for (unsigned r = 0; r < SCAN_ROWS; r++) {
            reading[c][r] = v;
        }
    }
}

static void eeprom_w16(uint32_t addr, uint16_t v)
{
    m.eeprom[addr - DATA_EEPROM_BASE] = (uint8_t)v;
    m.eeprom[addr - DATA_EEPROM_BASE + 1] = (uint8_t)(v >> 8);
}

static void factory_tables(uint16_t valid, int16_t f1)
{
    for (unsigned i = 0; i < 128; i++) {
        eeprom_w16(SCAN_FACTORY_F1_ADDR + 2 * i, (uint16_t)f1);
    }
    eeprom_w16(SCAN_FACTORY_VALID_ADDR, valid);
}

static void keys_reset(void)
{
    memset(scan_key_val, 0, sizeof scan_key_val);
    memset(scan_key_st, 0, sizeof scan_key_st);
}

/* ---- Tests: tables and pure logic --------------------------------------------------------------------- */

static void test_tables(void)
{
    const uint8_t row_bytes[10] = {0x01, 0x00, 0x02, 0x00, 0x04, 0x00, 0x00, 0x04, 0x00, 0x08};
    uint8_t got[10];
    for (unsigned r = 0; r < 5; r++) {
        got[2 * r] = (uint8_t)scan_row_mask[r];
        got[2 * r + 1] = (uint8_t)(scan_row_mask[r] >> 8);
    }
    CHECK(!memcmp(got, row_bytes, 10), "row masks");
    const uint8_t pop[15] = {0x1d, 0x1b, 0x1d, 0x1f, 0x1d, 0x1d, 0x1f, 0x1d, 0x1f, 0x1f, 0x1f, 0x1f, 0x1f, 0x1f, 0x1f};
    CHECK(!memcmp(scan_populated, pop, 15), "populated map");
    unsigned n = 0;
    for (unsigned c = 0; c < 15; c++) {
        n += (unsigned)__builtin_popcount(scan_populated[c]);
    }
    CHECK(n == 69, "69 populated cells, got %u", n);
    const unsigned holes[6][2] = {{0, 1}, {1, 2}, {2, 1}, {4, 1}, {5, 1}, {7, 1}};
    for (unsigned i = 0; i < 6; i++) {
        CHECK(!(scan_populated[holes[i][0]] & (1u << holes[i][1])), "cell (%u,%u) unpopulated", holes[i][0],
              holes[i][1]);
    }
    /* The reference's periods, except index 4: 1250 µs (e2 04) instead of 1000 (e8 03), ec-scan.md 2026-12-01 */
    const uint8_t per[14] = {0x10, 0x27, 0x40, 0x1f, 0xa0, 0x0f, 0xd0, 0x07, 0xe2, 0x04, 0x88, 0x13, 0xf8, 0x2a};
    for (unsigned i = 0; i < 7; i++) {
        CHECK((scan_period_us[i] & 0xFF) == per[2 * i] && (scan_period_us[i] >> 8) == per[2 * i + 1],
              "period %u", i);
    }
}

static void test_timer_math(void)
{
    /* ec-scan.md test vector 4 */
    CHECK(scan_next_compare(0xFF00, 0xFF10, 4000) == 0x0EA0, "compare wraps to 0x0EA0");
    CHECK(scan_next_compare(0xFF00, 0x0F00, 4000) == 0x1EA0, "late interrupt re-bases: 0x1EA0");
    CHECK(scan_next_compare(0x1000, 0x1000, 4000) == 0x1FA0, "on time");
    /* test vector 5: divider */
    CHECK(scan_rate_divider(0) == 2 && scan_rate_divider(4) == 1 && scan_rate_divider(6) == 1, "divider");
    unsigned phase = 0, notes = 0, div = scan_rate_divider(0);
    for (unsigned compare = 1; compare <= 6; compare++) {
        if (++phase >= div) {
            phase = 0;
            notes |= 1u << compare;
        }
    }
    CHECK(notes == ((1u << 2) | (1u << 4) | (1u << 6)), "index 0 notifies on compares 2, 4, 6");
    /* periods and effective rates */
    CHECK(scan_period_ticks(4) == 5000 && scan_period_ticks(6) == 44000 && scan_period_ticks(0) == 40000 &&
              scan_period_ticks(3) == 8000 && scan_period_ticks(9) == 5000,
          "period ticks (index 4: 1.25 ms = 5000 ticks; out of range -> index 4)");
    CHECK(scan_period_us[SCAN_RATE_INDEX_DEFAULT] == 1250u && scan_effective_rate(false, 4) == 4,
          "default index 4 = 1250 µs");
    /* The compare math at the 1.25 ms period: on time, wrap and a late interrupt */
    CHECK(scan_next_compare(0x1000, 0x1000, 5000) == 0x2388 && scan_next_compare(0xFF00, 0xFF10, 5000) == 0x1288 &&
              scan_next_compare(0xFF00, 0x1300, 5000) == 0x2688,
          "compare at 5000 ticks");
    CHECK(scan_effective_rate(true, 4) == 6 && scan_effective_rate(false, 3) == 3 &&
              scan_effective_rate(false, 5) == 4 && scan_effective_rate(false, 7) == 4,
          "effective rate");
    CHECK(scan_timer_psc(32000000u) == 7 && scan_timer_psc(4000000u) == 0, "TIM2 prescaler 7 / 0");
    /* Timing constants in ticks of 0.25 µs */
    CHECK(SCAN_USB_SETTLE_TICKS == 8 && SCAN_BAT_SETTLE_TICKS == 100 && SCAN_USB_DISCHARGE_TICKS == 8 &&
              SCAN_BAT_DISCHARGE_TICKS == 16 && SCAN_ADC_WAIT_TICKS == 4000,
          "timing constants");
    /* ADC strikes */
    uint8_t s = 0;
    CHECK(!scan_adc_strike(&s, true) && !scan_adc_strike(&s, true) && scan_adc_strike(&s, true), "3rd strike");
    s = 0;
    CHECK(!scan_adc_strike(&s, true) && !scan_adc_strike(&s, true) && !scan_adc_strike(&s, false) &&
              !scan_adc_strike(&s, true) && s == 1,
          "a completed pass clears the strikes");
}

static void test_oversampling_rule(void)
{
    /* ec-scan.md test vector 8 */
    CHECK(scan_oversampling_wanted(true, 6, false, true), "battery + battery OS -> on");
    CHECK(!scan_oversampling_wanted(true, 6, true, false), "battery uses the battery request");
    CHECK(!scan_oversampling_wanted(false, 4, true, false), "USB index 4 -> off");
    CHECK(scan_oversampling_wanted(false, 3, true, false), "USB index 3 -> on");
    CHECK(!scan_oversampling_wanted(false, 3, false, true), "USB uses the USB request");
}

typedef struct {
    unsigned cap, used, n;
    unsigned row[8];
    uint16_t cols[8];
    bool first[8];
} fake_queue_t;

static bool fake_send(unsigned row, uint16_t cols, bool first, void *ctx)
{
    fake_queue_t *q = ctx;
    if (q->used >= q->cap) {
        return false;
    }
    q->used++;
    q->row[q->n] = row;
    q->cols[q->n] = cols;
    q->first[q->n] = first;
    q->n++;
    return true;
}

static void test_publishing(void)
{
    /* ec-scan.md test vector 6 */
    uint16_t live[5] = {0, 0, 0, 0x2000, 0}, pub[5] = {0};
    fake_queue_t q = {.cap = 48};
    CHECK(scan_publish_rows(live, pub, fake_send, &q) == 1, "one message");
    CHECK(q.n == 1 && q.row[0] == 3 && q.cols[0] == 0x2000 && q.first[0], "row 3, 0x2000, first");
    q.n = 0;
    CHECK(scan_publish_rows(live, pub, fake_send, &q) == 0 && q.n == 0, "unchanged: no message");

    /* tasks.md test vector 2: capacity 1 */
    uint16_t l2[5] = {1, 2, 0, 0, 0}, p2[5] = {0};
    fake_queue_t q2 = {.cap = 1};
    scan_publish_rows(l2, p2, fake_send, &q2);
    CHECK(q2.n == 1 && q2.row[0] == 0 && q2.first[0], "only row 0 sent");
    q2.used = 0;
    scan_publish_rows(l2, p2, fake_send, &q2);
    CHECK(q2.n == 2 && q2.row[1] == 1 && q2.cols[1] == 2 && q2.first[1], "row 1 next pass (first of its pass)");
    l2[1] = 3;
    p2[1] = 0; /* pretend row 1 was refused, then changed again */
    q2.used = 0;
    scan_publish_rows(l2, p2, fake_send, &q2);
    CHECK(q2.n == 3 && q2.row[2] == 1 && q2.cols[2] == 3, "newest state sent");
}

/* ---- Tests: decision rules (calibration.md test vectors) ------------------------------------------- */

/* One reading, as the pass makes it. */
static bool feed1(unsigned col, unsigned row, uint16_t v) { return scan_decide(col, row, v, true); }

/* A reading held long enough for the edge confirmation (SCAN_KEY_PEND) to settle: the threshold rule alone. */
static bool feed(unsigned col, unsigned row, uint16_t v)
{
    bool got = feed1(col, row, v);
    if (scan_key_st[SCAN_CELL(col, row)] & SCAN_KEY_PEND) {
        scan_pass_ms += SCAN_RELEASE_MS;
        got = feed1(col, row, v);
    }
    return got;
}

static void test_factory_rule(void)
{
    settings_defaults(&g_settings);
    scan_calib_init();

    /* 1. Rest 180, F1 1667 (¥ = col 13, row 4), validity 0xAAAA -> T = 1847 */
    factory_tables(0xAAAA, 1667);
    keys_reset();
    for (int i = 0; i < 16; i++) {
        feed(13, 4, 180);
    }
    CHECK(KEY_T(SCAN_CELL(13, 4)) == 1847, "T = 1847, got %u", KEY_T(SCAN_CELL(13, 4)));
    CHECK(scan_diag_value(5, 13 * 8 + 4) == 180 && scan_diag_value(6, 13 * 8 + 4) == 16 &&
              scan_diag_value(3, 13 * 8 + 4) == 1847 && scan_diag_value(4, 13 * 8 + 4) == 180,
          "packed state: kinds 5, 6, 3, 4 = rest 180, 16 samples, T 1847, T - F1 180");
    const uint16_t in[10] = {180, 1846, 1847, 1848, 1900, 1798, 1797, 1796, 1848, 0};
    const bool want[10] = {0, 0, 0, 1, 1, 1, 0, 0, 1, 0};
    for (int i = 0; i < 10; i++) {
        bool got = feed(13, 4, in[i]);
        CHECK(got == want[i], "factory rule reading %u -> %d", in[i], want[i]);
    }

    /* 2. 175/185 alternating -> rest 180; 0 x 15 + 15 -> rest 0 */
    keys_reset();
    for (int i = 0; i < 16; i++) {
        feed(0, 0, (i & 1) ? 185 : 175);
    }
    CHECK(KEY_T(0) == 180 + 1667, "rest 180");
    keys_reset();
    for (int i = 0; i < 15; i++) {
        feed(0, 0, 0);
    }
    feed(0, 0, 15);
    CHECK(KEY_T(0) == 1667, "rest 0");

    /* 3. bounds */
    keys_reset();
    for (int i = 0; i < 16; i++) {
        feed(0, 0, 701);
    }
    CHECK(KEY_T(0) == 0, "rest 701 -> no T");
    CHECK(scan_diag_value(5, 0) == 701 && scan_diag_value(3, 0) == 0, "no T: kind 5 is the learned rest (701)");
    factory_tables(0xAAAA, 1900);
    keys_reset();
    for (int i = 0; i < 16; i++) {
        feed(0, 0, 700);
    }
    CHECK(KEY_T(0) == 2600, "rest 700 + F1 1900 -> 2600");
    int16_t bad[2] = {799, 2601};
    for (int b = 0; b < 2; b++) {
        factory_tables(0xAAAA, bad[b]);
        keys_reset();
        for (int i = 0; i < 16; i++) {
            feed(0, 0, 100);
        }
        CHECK(KEY_T(0) == 0, "F1 %d -> no T", bad[b]);
    }
    factory_tables(0xAAAB, 1667);
    keys_reset();
    for (int i = 0; i < 16; i++) {
        feed(0, 0, 100);
    }
    CHECK(KEY_T(0) == 0, "validity 0xAAAB -> no T");
    factory_tables(0x0000, 1667);
    keys_reset();
    for (int i = 0; i < 40; i++) {
        feed(0, 0, 100);
    }
    CHECK(KEY_T(0) == 0 && KEY_N(0) == 16, "no re-learning after the 16th sample");

    /* 4. invalid samples don't count */
    factory_tables(0xAAAA, 1667);
    keys_reset();
    for (int i = 0; i < 15; i++) {
        feed(0, 0, 180);
    }
    scan_decide(0, 0, 0, false);
    CHECK(KEY_T(0) == 0, "invalid sample not counted");
    feed(0, 0, 180);
    CHECK(KEY_T(0) == 1847, "T set on the 17th sample");

    /* 5. before T, the classic fallback with defaults */
    keys_reset();
    CHECK(feed(0, 0, 2578) == 1, "2578 presses");
    keys_reset();
    CHECK(feed(0, 0, 2577) == 0, "2577 doesn't");
    keys_reset();
    feed(0, 0, 3000);
    CHECK(feed(0, 0, 2343) == 1, "2343 stays pressed");
    CHECK(feed(0, 0, 2342) == 0, "2342 releases");

    /* 7 (ec-scan.md): invalid sample for a pressed key keeps it pressed */
    keys_reset();
    feed(0, 0, 3000);
    CHECK(scan_decide(0, 0, 0, false) == 1, "invalid sample keeps pressed");

    /* A key down when its T appears: judged with the down rule */
    keys_reset();
    for (int i = 0; i < 15; i++) {
        feed(1, 0, 3000); /* pressed by the fallback; rest will be > 700 -> no T */
    }
    feed(1, 0, 3000);
    CHECK(KEY_T(SCAN_CELL(1, 0)) == 0, "held at power-up -> no T");
}

static void test_classic_table(void)
{
    /* calibration.md classic fallback table (A 750, H 100, Z 50) */
    const struct { uint16_t b, p; uint32_t scale; uint16_t press, rel; } t[4] = {
        {800, 3170, 27652, 2578, 2342},
        {150, 2900, 23831, 2213, 1940},
        {20, 4095, 16082, 3077, 2672},
        {2000, 4095, 31282, 3572, 3363},
    };
    factory_tables(0, 0);
    for (int i = 0; i < 4; i++) {
        uint32_t sc = scan_scale_for(t[i].b, t[i].p);
        CHECK(sc == t[i].scale, "scale %u/%u = %u, got %u", t[i].b, t[i].p, t[i].scale, sc);
        unsigned press = 0, rel = 0;
        for (unsigned r = 0; r < 4096; r++) {
            if (!press && scan_travel((uint16_t)r, t[i].b, sc) >= 750) {
                press = r;
            }
            if (scan_travel((uint16_t)r, t[i].b, sc) <= 650) {
                rel = r;
            }
        }
        CHECK(press == t[i].press && rel == t[i].rel, "range %u/%u: press %u rel %u", t[i].b, t[i].p, press, rel);
        /* the same through scan_decide on one key with this range */
        settings_defaults(&g_settings);
        g_settings.baseline[0] = t[i].b;
        g_settings.peak[0] = t[i].p;
        scan_calib_init();
        CHECK(feed(0, 0, t[i].press - 1) == 0 && feed(0, 0, t[i].press) == 1 && feed(0, 0, t[i].rel + 1) == 1 &&
                  feed(0, 0, t[i].rel) == 0,
              "decide at the range %u/%u boundaries", t[i].b, t[i].p);
    }
    CHECK(scan_scale_for(800, 900) == 65536 && scan_scale_for(900, 800) == 65536, "range < 150 -> 1000");
    CHECK(scan_travel(4095, 0, 65536) == 1100, "travel capped at 1100");
}

static uint16_t reading_for_travel(uint16_t travel)
{
    uint32_t sc = scan_scale_for(800, 3170);
    if (travel == 0) {
        return 0;
    }
    for (unsigned r = 0; r < 4096; r++) {
        if (scan_travel((uint16_t)r, 800, sc) >= travel) {
            return (uint16_t)r;
        }
    }
    return 4095;
}

/* calibration.md "No rapid trigger" (2026-12-01): a settings record with byte 308 non-zero gives the classic
 * fallback, for keys without T and for every key's first 15 samples; the snapshot ignores the byte. */
static void test_no_rapid_trigger(void)
{
    static const uint8_t rt_bytes[4] = {0, 1, 2, 0xFF};
    scan_params_t ref, p;
    settings_defaults(&g_settings);
    scan_params_snapshot(&ref);
    CHECK(ref.press_point == 750 && ref.release_point == 650, "classic P 750 R 650");
    CHECK(reading_for_travel(750) == 2578 && reading_for_travel(1000) == 3171 && reading_for_travel(650) == 2341,
          "readings for travel");
    /* The old rapid-trigger vector's travel sequence: classic results (press at >= 750, release at <= 650), where
     * rapid trigger would have released at 850 and pressed again at 850. */
    const uint16_t tr[19] = {0, 500, 749, 750, 900, 1000, 860, 851, 850, 849, 824, 850, 874, 875, 600, 60, 50, 700, 750};
    const uint8_t classic[19] = {0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1};
    for (unsigned b = 0; b < 4; b++) {
        settings_defaults(&g_settings);
        g_settings.rt_byte = rt_bytes[b];
        g_settings.custom_calibration = false; /* RT used to raise p and r to 100 here */
        g_settings.rt_press = 1100;
        g_settings.rt_release = 30;
        g_settings.bottom_dead_zone = 10;
        scan_calib_init();
        scan_params_snapshot(&p);
        CHECK(!memcmp(&p, &ref, sizeof p), "byte 308 = %u: the classic snapshot", rt_bytes[b]);
        factory_tables(0, 0); /* no T: the fallback decides every sample */
        keys_reset();
        bool ok = true;
        for (int i = 0; i < 19; i++) {
            ok &= feed(2, 0, reading_for_travel(tr[i])) == classic[i];
        }
        CHECK(ok, "byte 308 = %u: classic results for the old RT sequence", rt_bytes[b]);
        /* Before T (samples 1-15), with T to come: calibration.md vector 5 */
        factory_tables(0xAAAA, 1667);
        keys_reset();
        CHECK(feed(2, 0, 2577) == 0 && feed(2, 0, 2578) == 1 && feed(2, 0, 2343) == 1 && feed(2, 0, 2342) == 0 &&
                  feed(2, 0, 2500) == 0,
              "byte 308 = %u: first samples on the classic fallback", rt_bytes[b]);
    }

    /* Per-pass snapshot rules (classic): caps at 1000, R = max(Z, A - H) */
    settings_defaults(&g_settings);
    g_settings.actuation = 1125;
    g_settings.classic_release = 1125;
    scan_params_snapshot(&p);
    CHECK(p.press_point == 1000 && p.release_point == 50, "A and H capped at 1000; A <= H: R = Z");
    g_settings.actuation = 75;
    g_settings.classic_release = 100;
    scan_params_snapshot(&p);
    CHECK(p.release_point == 50, "A <= H: R = Z");
    g_settings.actuation = 120;
    scan_params_snapshot(&p);
    CHECK(p.release_point == 50, "R = max(Z, A - H)");
    settings_defaults(&g_settings);
    scan_calib_init();
}

/* ---- Tests: settings record ---------------------------------------------------------------------------- */

static const uint8_t tail_p1[28] = {0x00, 0x05, 0xee, 0x02, 0x19, 0x00, 0x19, 0x00, 0x32, 0x00,
                                    0x84, 0x16, 0x0f, 0x89, 0x64, 0x00, 0x00, 0x0f, 0x32, 0x50,
                                    0x28, 0x0a, 0x12, 0x03, 0xc0, 0x9f, 0x3e, 0xa6};

static void test_settings_record(void)
{
    CHECK(settings_crc16((const uint8_t *)"123456789", 9) == 0x29B1, "CRC check value");

    settings_t s, r;
    uint8_t rec[SETTINGS_RECORD_SIZE];
    settings_defaults(&s);
    s.last_profile = 1;
    settings_record_build(&s, rec);
    const uint8_t head[8] = {0x45, 0x4a, 0x4b, 0x48, 0x02, 0x4b, 0x55, 0x15};
    CHECK(!memcmp(rec, head, 8), "header, CRC 0x1555");
    bool body_ok = true;
    for (unsigned i = 0; i < 75; i++) {
        body_ok &= rec[8 + 2 * i] == 0x20 && rec[9 + 2 * i] == 0x03;
        body_ok &= rec[158 + 2 * i] == 0x62 && rec[159 + 2 * i] == 0x0c;
    }
    CHECK(body_ok, "baseline 800 x 75, peak 3170 x 75");
    CHECK(!memcmp(rec + 308, tail_p1, 28), "bytes 308-335 (profile 1)");
    s.last_profile = 0;
    settings_record_build(&s, rec);
    CHECK(rec[335] == 0x86 && rec[6] == 0x37 && rec[7] == 0x31, "profile 0: byte 335 0x86, CRC 0x3137");

    /* Round trip */
    s.last_profile = 2;
    settings_record_build(&s, rec);
    CHECK(settings_parse(&r, rec), "built record parses");
    CHECK(r.record_valid && r.last_profile == 2 && r.actuation == 750 && r.scan_rate == 4 && r.power_saving &&
              r.custom_calibration && r.permissive_hold && r.tapping_term == 22 && r.led_mode[0] == 2 &&
              r.led_mode[1] == 3 && r.indicator_flags == 0x0F && r.short_action == 1 && r.deep_index == 2 &&
              r.sleep_minutes == 30 && r.peak[74] == 3170,
          "round trip");

    /* Bad CRC / magic / version: defaults */
    rec[100] ^= 1;
    CHECK(!settings_parse(&r, rec) && !r.record_valid && r.last_profile == 0, "bad CRC -> defaults");
    rec[100] ^= 1;
    rec[4] = 1;
    CHECK(!settings_parse(&r, rec), "version 1 -> defaults");
    rec[4] = 2;

#define REBUILD_CRC()                                                       \
    do {                                                                    \
        uint16_t c_ = settings_crc16(rec + 8, SETTINGS_RECORD_SIZE - 8);     \
        rec[6] = (uint8_t)c_;                                               \
        rec[7] = (uint8_t)(c_ >> 8);                                        \
    } while (0)

    /* Load rules */
    settings_defaults(&s);
    settings_record_build(&s, rec);
    rec[308] = 2;                       /* RT byte: kept as stored, never used */
    rec[310] = 40; rec[311] = 0;        /* actuation 40 */
    rec[316] = 50; rec[317] = 0;        /* reset zone 50 -> actuation 75 */
    rec[312] = 10; rec[313] = 0;        /* press 10: out of range */
    rec[318] = 0x07;                    /* rate 7: out of range -> 4; power saving off */
    rec[319] = 51;                      /* tapping 51 -> 22 */
    rec[320] = 50;
    rec[330] = 0xB5;                    /* LED0 5 -> 2; probe 11 -> 1 */
    rec[331] = 0x24;                    /* LED1 4, GE overrides 2 */
    rec[309] = 11;                      /* BDZ 11: out of range */
    rec[324] = 2;                       /* curve enable 2 -> 0 */
    rec[328] = 45;                      /* depth 45 ok */
    REBUILD_CRC();
    CHECK(settings_parse(&r, rec), "valid");
    CHECK(r.rt_byte == 2 && r.actuation == 75 && r.reset_zone == 50 && r.rt_press == 25 && r.scan_rate == 4 &&
              !r.power_saving && r.tapping_term == 22 && r.quick_tap_term == 50 && r.led_mode[0] == 2 &&
              r.led_mode[1] == 4 && r.sleep_probe_hz == 1 && r.grave_esc_overrides == 2 &&
              r.bottom_dead_zone == 5 && r.curve[0] == 0 && r.curve[4] == 45,
          "load rules");
    g_settings = r;
    scan_params_t p;
    scan_params_snapshot(&p);
    CHECK(p.press_point == 75 && p.release_point == 50, "byte 308 = 2: still classic (no rapid trigger)");
    {
        uint8_t out[SETTINGS_RECORD_SIZE];
        for (unsigned b = 0; b < 3; b++) {
            static const uint8_t vals[3] = {2, 1, 0xFF};
            r.rt_byte = vals[b];
            settings_record_build(&r, out);
            CHECK(out[308] == vals[b], "byte 308 = 0x%02X written back unchanged", vals[b]);
        }
        settings_record_build(&g_settings, out);
        CHECK(out[308] == 2, "load then build keeps byte 308 = 2");
    }
    rec[332] = 0x00; /* BDZ byte not valid, older Hybrid format */
    rec[309] = 7;
    REBUILD_CRC();
    settings_parse(&r, rec);
    CHECK(r.bottom_dead_zone == 5 && r.deep_index == 2 && r.long_action == ((rec[335] >> 3) & 3), "bit 6 / bit 7 clear");
    rec[332] = 0x40;
    REBUILD_CRC();
    settings_parse(&r, rec);
    CHECK(r.bottom_dead_zone == 7, "BDZ with bit 6");

    /* Custom calibration ranges */
    settings_defaults(&s);
    settings_record_build(&s, rec);
    rec[8] = 19; rec[9] = 0;            /* cell 0 baseline 19 -> 800 */
    rec[10] = 0xD0; rec[11] = 0x07;     /* cell 1 baseline 2000 */
    rec[160] = 0x66; rec[161] = 0x08;   /* cell 1 peak 2150: not > 2000 + 150 -> 3170 */
    rec[12] = 100; rec[13] = 0;         /* cell 2 baseline 100 */
    rec[162] = 0xFF; rec[163] = 0x0F;   /* cell 2 peak 4095 */
    REBUILD_CRC();
    settings_parse(&r, rec);
    CHECK(r.baseline[0] == 800 && r.baseline[1] == 2000 && r.peak[1] == 3170 && r.baseline[2] == 100 &&
              r.peak[2] == 4095,
          "stored ranges");
    rec[321] &= (uint8_t)~0x08;         /* custom calibration clear: defaults for every cell */
    REBUILD_CRC();
    settings_parse(&r, rec);
    CHECK(!r.custom_calibration && r.baseline[1] == 800 && r.peak[2] == 3170, "custom calibration clear");

    /* Bluetooth fields */
    settings_defaults(&s);
    settings_record_build(&s, rec);
    rec[333] = 0xC0 | 62;               /* sleep minutes field 62: out of range; BT OS on */
    rec[334] = 0x01 | (3 << 1) | (5 << 5);
    REBUILD_CRC();
    settings_parse(&r, rec);
    CHECK(r.bt_oversampling && r.sleep_minutes == 30 && !r.matrix_wake && r.indicator_flags == 0x0F, "BT gate");
    rec[333] = 0x80 | 11;
    rec[335] = 0x80 | (3 << 5) | 31;    /* packed 31: deep 10 -> deep/long default, others taken */
    REBUILD_CRC();
    settings_parse(&r, rec);
    CHECK(!r.bt_oversampling && r.sleep_minutes == 10 && r.matrix_wake && r.indicator_flags == 3 &&
              r.short_action == 5 && r.last_profile == 3 && r.deep_index == 2 && r.long_action == 0,
          "BT fields");
    rec[335] = 0x80 | (1 << 5) | 29;    /* deep 9, long 2 */
    REBUILD_CRC();
    settings_parse(&r, rec);
    CHECK(r.deep_index == 9 && r.long_action == 2 && r.last_profile == 1, "packed deep/long");
    rec[335] = 0x00 | 0x1F;             /* bit 7 clear: none of the extended fields */
    REBUILD_CRC();
    settings_parse(&r, rec);
    CHECK(r.last_profile == 0 && r.short_action == 1 && r.indicator_flags == 0x0F, "extended fields need bit 7");

    /* Writable check (eeprom.md test vector 5) */
    uint8_t cur[SETTINGS_RECORD_SIZE] = {0};
    CHECK(settings_record_writable(cur), "all zero -> writable");
    cur[0] = 0x45; cur[1] = 0x43; cur[2] = 0x4B; cur[3] = 0x48;
    CHECK(!settings_record_writable(cur), "ANSI magic -> not writable");
    cur[1] = 0x4A;
    cur[4] = 1;
    cur[330] = 1;
    CHECK(settings_record_writable(cur), "JIS v1 with byte 330 set -> writable (reference: not)");
    cur[330] = 0;
    CHECK(settings_record_writable(cur), "JIS v1, tail zero -> writable");
    memset(cur, 0xFF, sizeof cur);
    cur[0] = 0x45; cur[1] = 0x4A; cur[2] = 0x4B; cur[3] = 0x48;
    CHECK(settings_record_writable(cur), "JIS magic, version 0xFF, all other bytes 0xFF -> writable");
    settings_record_build(&s, cur);
    CHECK(settings_record_writable(cur), "our record -> writable");
    memset(cur, 0, sizeof cur);
    cur[200] = 1;
    CHECK(!settings_record_writable(cur), "magic 0 with data -> not writable");

    /* Profile setter */
    settings_defaults(&g_settings);
    CHECK(!settings_record_set_last_profile(0) && settings_record_set_last_profile(1) && g_settings.last_profile == 1,
          "profile setter reports a change");

    /* Load from the EEPROM model */
    settings_defaults(&s);
    s.scan_rate = 2;
    settings_record_build(&s, m.eeprom + (SETTINGS_RECORD_ADDR - DATA_EEPROM_BASE));
    CHECK(settings_record_load() && g_settings.scan_rate == 2, "load from 0x08081500");
    memset(m.eeprom + (SETTINGS_RECORD_ADDR - DATA_EEPROM_BASE), 0, SETTINGS_RECORD_SIZE);
    CHECK(!settings_record_load() && g_settings.scan_rate == 4, "no record -> defaults");
}

/* ---- Tests: the pass on the register model ------------------------------------------------------- */

static void boot(void)
{
    memset(&m, 0, sizeof m);
    adc_reset_model();
    m.rcc.APB2ENR = 0;
    factory_tables(0xAAAA, 1667);
    scan_on_battery = false;
    scan_timer_running = false;
    scan_adc_needs_recovery = false;
    platform_core_clock_hz = PLATFORM_CORE_CLOCK_USB_HZ;
    delay_calls = 0;
    platform_matrix_hw_init(); /* before the scheduler: no TIM2 yet */
    scan_timer_running = true; /* the scan task's TIM2 (the model counts one tick per step) */
    battery_mode_expected = false;
}

static void test_init(void)
{
    boot();
    CHECK((m.rcc.IOPENR & 0xF) == 0xF, "GPIO A-D clocks");
    gpio_regs_t *b = &m.gpio[1], *c = &m.gpio[2], *a = &m.gpio[0];
    for (unsigned pin = 0; pin < 16; pin++) {
        bool out = (0xFC07u >> pin) & 1u;
        if (out) {
            CHECK(((b->MODER >> (2 * pin)) & 3) == 1 && ((b->OSPEEDR >> (2 * pin)) & 3) == 3, "PB%u output, very high", pin);
        }
    }
    CHECK((b->ODR & 0x0C07) == 0x0C07 && (b->ODR & 0xF000) == 0, "rows high, PB12-15 at reset level");
    CHECK((c->ODR & (1u << 14)) && !(c->ODR & ((1u << 6) | (1u << 7) | (1u << 8))), "PC14 high, PC6-8 low");
    CHECK(((a->MODER >> 2) & 3) == 3, "PA1 analog");
    CHECK(delay_calls == 1 && delay_last_us >= 2000, "ADC regulator wait >= 2 ms, timed");
    CHECK((cr_hw & ADC_CR_ADEN) && (cr_hw & ADC_CR_ADVREGEN) && (isr_hw & ADC_ISR_ADRDY), "ADC enabled");
    CHECK(m.adc.CFGR1 == 0 && m.adc.CFGR2 == SCAN_CFGR2_CKMODE_USB && m.adc.CHSELR == 2 && m.adc.SMPR == 0,
          "ADC configuration");
    CHECK(g_settings.scan_rate == 4 && !g_settings.record_valid, "settings: defaults without a record");
}

static void test_pass_order_and_timing(void)
{
    boot();
    set_all_readings(180);
    uint16_t mat[5] = {0};
    obs_reset();
    scan_pass_result_t r = scan_pass(mat);
    CHECK(r == SCAN_PASS_SAME, "pass ok, nothing pressed (%d)", r);
    CHECK(n_strobes == 69 && n_conversions == 69, "69 strobes and conversions, got %u/%u", n_strobes, n_conversions);
    /* order: columns 0..14, rows 0..4, populated only */
    unsigned i = 0;
    bool order_ok = true;
    for (unsigned col = 0; col < 15; col++) {
        for (unsigned row = 0; row < 5; row++) {
            if (!(scan_populated[col] & (1u << row))) {
                continue;
            }
            order_ok &= strobes[i].col == col && strobes[i].row == row;
            i++;
        }
    }
    CHECK(order_ok, "scan order");
    CHECK(strobes[0].col == 0 && strobes[0].row == 0 && strobes[1].row == 2 && strobes[4].col == 1 &&
              strobes[5].row == 1 && strobes[68].col == 14 && strobes[68].row == 4,
          "starts (0,0),(0,2)..., ends (14,4)");
    for (i = 0; i < 69; i++) {
        if (strobes[i].col == 7 && strobes[i].row == 4) {
            CHECK(strobes[i].sela == 1 && strobes[i].selb == 0 && strobes[i + 1].col == 8 && strobes[i + 1].row == 0 &&
                      strobes[i + 1].sela == 0 && strobes[i + 1].selb == 1,
                  "select lines switch between (7,4) and (8,0)");
        }
        if (strobes[i].col == 13) {
            CHECK(strobes[i].addr == 5 && strobes[i].sela == 0 && strobes[i].selb == 1,
                  "column 13: PB12=1 PB13=0 PB14=1, PC6=0, PB15=1");
        }
        if (strobes[i].col < 8) {
            CHECK(strobes[i].addr == strobes[i].col && strobes[i].sela == 1 && strobes[i].selb == 0, "column %u mux",
                  strobes[i].col);
        }
    }
    CHECK(select_errors == 0, "select lines never equal at a strobe");
    CHECK(timing_errors == 0, "USB timing: discharge >= 2 µs, settle >= 2 µs (min %u / %u ticks)", min_discharge,
          min_settle);
    CHECK(mask_errors == 0, "interrupt masking: discharge end to row release");
    CHECK(min_settle >= 8 && min_discharge >= 8, "minimums in ticks %u %u", min_discharge, min_settle);
    CHECK(!(m.gpio[2].ODR & SCAN_PC_OPAMP) && (m.gpio[2].ODR & SCAN_PC_SENSOR_PWR) && !(m.gpio[3].ODR & SCAN_PD_PD2),
          "after the pass: op-amp off, sensor on, PD2 low");
    CHECK((m.gpio[1].ODR & 0x0C07) == 0x0C07 && !(m.gpio[2].ODR & SCAN_PC_DISCHARGE), "rows released, discharge off");
    CHECK((m.gpio[2].ODR & SCAN_PC_SELA) == 0 && (m.gpio[1].ODR & SCAN_PB_SELB) && ((m.gpio[1].ODR >> 12) & 7) == 6,
          "idle: last column's address and selects");
    CHECK(cr_hw & ADC_CR_ADEN, "USB: ADC stays enabled between passes");
}

/* A pass, repeated after SCAN_RELEASE_MS if an edge is pending, so the edge is reported. */
static scan_pass_result_t pass_settled(uint16_t *mat)
{
    scan_pass_result_t r = scan_pass(mat);
    for (unsigned i = 0; i < SCAN_CELLS; i++) {
        if (scan_key_st[i] & SCAN_KEY_PEND) {
            scan_pass_ms += SCAN_RELEASE_MS;
            scan_pass_result_t r2 = scan_pass(mat);
            return r2 == SCAN_PASS_SAME ? r : r2;
        }
    }
    return r;
}

static void test_pass_decisions(void)
{
    boot();
    set_all_readings(180);
    uint16_t mat[5] = {0};
    for (int i = 0; i < 16; i++) {
        scan_pass(mat);
    }
    CHECK(KEY_T(SCAN_CELL(13, 4)) == 1847 && KEY_T(SCAN_CELL(0, 0)) == 1847,
          "16 passes: factory thresholds");
    CHECK(KEY_N(SCAN_CELL(0, 1)) == 0, "unpopulated cell never sampled");
    reading[13][4] = 1848;
    reading[13][3] = 2000;
    CHECK(pass_settled(mat) == SCAN_PASS_CHANGED && mat[4] == (1u << 13) && mat[3] == (1u << 13), "¥ and RShift pressed");
    CHECK(scan_pass(mat) == SCAN_PASS_SAME, "unchanged");
    /* invalid sample (EOC never comes) for a pressed key: bit stays */
    eoc_fail_col = 13;
    eoc_fail_row = 4;
    reading[13][4] = 0;
    CHECK(scan_pass(mat) == SCAN_PASS_SAME && (mat[4] & (1u << 13)), "invalid sample keeps the key pressed");
    eoc_fail_col = eoc_fail_row = -1;
    CHECK(pass_settled(mat) == SCAN_PASS_CHANGED && !(mat[4] & (1u << 13)), "valid reading releases it");
    /* ADSTP stuck: every sample invalid, nothing changes; two cells in a row timed out, so the ADC is not polled
     * again this pass and the pass counts as an ADC timeout (recovery, strike) */
    stuck_adstp = true;
    reading[13][3] = 0;
    obs_reset();
    CHECK(scan_pass(mat) == SCAN_PASS_ADC_TIMEOUT && mat[3] == (1u << 13) && n_conversions == 0,
          "ADSTP stuck: no conversions, ADC timeout");
    stuck_adstp = false;
    scan_adc_needs_recovery = false;
}

static void test_battery_and_oversampling(void)
{
    boot();
    set_all_readings(180);
    uint16_t mat[5] = {0};
    scan_pass(mat);

    /* Switch to battery (hybrid.md 3): ADC off, clock 4 MHz, finish. */
    CHECK(scan_power_prepare_switch() && !(cr_hw & ADC_CR_ADEN), "prepare: ADC disabled");
    platform_core_clock_hz = 4000000u;
    m.tim2.CNT = 0x1234;
    CHECK(scan_power_finish_switch(true), "finish to battery");
    CHECK(m.tim2.PSC == 0 && m.tim2.CNT >= 0x1234 && m.tim2.CNT < 0x1240, "TIM2 PSC 0, count kept");
    CHECK((m.adc.CFGR2 & ADC_CFGR2_CKMODE) == SCAN_CFGR2_CKMODE_BAT && (m.adc.CFGR1 & ADC_CFGR1_AUTOFF) &&
              !(cr_hw & ADC_CR_ADEN),
          "battery ADC: PCLK/4, AUTOFF, not enabled");
    battery_mode_expected = true;
    obs_reset();
    CHECK(scan_pass(mat) == SCAN_PASS_SAME && n_conversions == 69, "battery pass");
    CHECK(timing_errors == 0, "battery timing: discharge >= 4 µs since release, settle >= 25 µs (min %u / %u)",
          min_discharge, min_settle);
    CHECK(min_settle >= 100 && min_discharge >= 16, "battery minimums %u %u", min_discharge, min_settle);
    CHECK(mask_errors == 0, "battery: interrupts restored after ADSTART");
    CHECK(n_adstart_aden0 == 69, "reference behaviour: ADSTART with ADEN = 0 and AUTOFF (open question 1)");
    CHECK(!(cr_hw & ADC_CR_ADEN), "battery: ADC disabled after the pass");
    CHECK(!(m.adc.CFGR2 & ADC_CFGR2_OVSE), "no oversampling by default");

    g_settings.bt_oversampling = true;
    scan_pass(mat);
    CHECK((m.adc.CFGR2 & SCAN_CFGR2_OVS_BITS) == SCAN_CFGR2_OVS_4X && scan_os_applied, "battery OS: 4x, shift 2");
    CHECK((m.adc.CFGR2 & ADC_CFGR2_CKMODE) == SCAN_CFGR2_CKMODE_BAT, "CKMODE untouched by OS change");

    /* Back to USB */
    CHECK(scan_power_prepare_switch(), "prepare");
    platform_core_clock_hz = PLATFORM_CORE_CLOCK_USB_HZ;
    CHECK(scan_power_finish_switch(false), "finish to USB");
    CHECK(m.tim2.PSC == 7 && !(m.adc.CFGR1 & ADC_CFGR1_AUTOFF) &&
              (m.adc.CFGR2 & ADC_CFGR2_CKMODE) == SCAN_CFGR2_CKMODE_USB && (cr_hw & ADC_CR_ADEN),
          "USB again: PSC 7, AUTOFF off, PCLK/2, enabled");
    battery_mode_expected = false;
    g_settings.oversampling = true;
    g_settings.scan_rate = 4;
    scan_pass(mat);
    CHECK(!(m.adc.CFGR2 & ADC_CFGR2_OVSE) && (cr_hw & ADC_CR_ADEN), "USB index 4: OS off, ADC re-enabled");
    g_settings.scan_rate = 3;
    scan_pass(mat);
    CHECK((m.adc.CFGR2 & ADC_CFGR2_OVSE) && (cr_hw & ADC_CR_ADEN), "USB index 3: OS on, ADC re-enabled");
    settings_defaults(&g_settings);
}

static void test_adc_timeouts(void)
{
    boot();
    set_all_readings(180);
    uint16_t mat[5] = {0};
    reading[0][0] = 3000;
    pass_settled(mat);
    CHECK(mat[0] == 1, "Ctrl pressed");
    /* Something disabled the ADC and ADRDY never comes: the start-of-pass wait gives up after 1 ms. */
    scan_power_prepare_switch();
    stuck_adrdy = true;
    reading[0][0] = 0;
    obs_reset();
    uint16_t t0 = now();
    scan_pass_result_t r = scan_pass(mat);
    uint16_t took = (uint16_t)(now() - t0);
    CHECK(r == SCAN_PASS_ADC_TIMEOUT && n_strobes == 0 && mat[0] == 1, "timeout: pass ends, keys keep state");
    CHECK(took >= 4000 && took < 4100, "gave up after 1 ms (%u ticks)", took);
    CHECK(scan_adc_needs_recovery, "recovery pending");
    /* Recovery: ADDIS, clock off, reset, init again */
    stuck_adrdy = false;
    scan_adc_recover();
    CHECK(!scan_adc_needs_recovery && (cr_hw & ADC_CR_ADEN) && (isr_hw & ADC_ISR_ADRDY) &&
              m.adc.CFGR2 == SCAN_CFGR2_CKMODE_USB && !scan_os_applied,
          "ADC re-initialised");
    CHECK(pass_settled(mat) == SCAN_PASS_CHANGED && mat[0] == 0, "next pass works");
    /* Without the scan timer (boot), the bound is a poll count */
    scan_timer_running = false;
    scan_power_prepare_switch();
    stuck_adrdy = true;
    CHECK(scan_pass(mat) == SCAN_PASS_ADC_TIMEOUT, "poll-bounded timeout before the timer runs");
    stuck_adrdy = false;
    scan_timer_running = true;
    scan_adc_recover();
}

static void test_sensor_power(void)
{
    boot();
    scan_sensor_off(true);
    CHECK(!(m.gpio[2].ODR & (SCAN_PC_SENSOR_PWR | SCAN_PC_OPAMP | SCAN_PC_DISCHARGE | SCAN_PC_SELA)) &&
              !(m.gpio[1].ODR & SCAN_PB_ALL_OFF) && !(cr_hw & ADC_CR_ADEN),
          "power-off pins and ADC");
    scan_sensor_on();
    host_model_step();
    host_model_step();
    host_model_step();
    CHECK((m.gpio[2].ODR & SCAN_PC_SENSOR_PWR) && (cr_hw & ADC_CR_ADEN), "power-on: PC14, ADEN");
    m.gpio[2].IDR = 1u << 13;
    CHECK(scan_battery_pin(), "PC13 high = battery");
}

/* ---- Tests: op-amp warm-up (ec-scan.md test vector 9, revised 2026-12-01 after the hardware failure) -------- */

static void test_warmup(void)
{
    CHECK(SCAN_USB_WARMUP_TICKS >= 400 && SCAN_BAT_WARMUP_TICKS >= 800, "warm-up constants >= 400 / 800 ticks");

    /* USB, the first passes right after reset (the rest-learning passes) and later ones */
    boot();
    set_all_readings(180);
    uint16_t mat[5] = {0};
    warm_reset();
    for (int i = 0; i < 40; i++) {
        scan_pass(mat);
    }
    CHECK(warm_passes == 40, "every pass: PC7 high, then the column-0 address write (%u)", warm_passes);
    CHECK(warm_min_seen >= 400 && warm_max_seen < 420, "USB warm-up >= 400 ticks on every pass, first included (%u..%u)",
          warm_min_seen, warm_max_seen);
    CHECK(warm_irq_masked == 0, "interrupts enabled during the warm-up");
    CHECK(warm_strobed == 0, "no cell strobed before the column-0 address write");
    CHECK(KEY_T(0) == 1847, "Ctrl's rest learned with the same warm-up (T = 1847)");

    /* the first pass after reset on its own */
    boot();
    warm_reset();
    scan_pass(mat);
    CHECK(warm_passes == 1 && warm_min_seen >= 400 && warm_irq_masked == 0 && warm_strobed == 0,
          "first pass after reset: warm-up %u ticks", warm_min_seen);

    /* a simulated 50 µs interrupt inside the warm-up: never shorter, at most 50 µs longer than the minimum */
    static const int at[3] = {5, 200, 395};
    for (int k = 0; k < 3; k++) {
        boot();
        warm_reset();
        irq_at = at[k];
        irq_ticks = 200;
        scan_pass(mat);
        irq_at = -1;
        CHECK(warm_passes == 1 && warm_min_seen >= 400 && warm_min_seen <= 400 + 200 + 4,
              "interrupt of 50 µs at step %d: column 0 after %u ticks (400..604)", at[k], warm_min_seen);
    }

    /* battery: 200 µs */
    boot();
    set_all_readings(180);
    scan_pass(mat);
    scan_power_prepare_switch();
    platform_core_clock_hz = 4000000u;
    scan_power_finish_switch(true);
    battery_mode_expected = true;
    warm_reset();
    for (int i = 0; i < 3; i++) {
        scan_pass(mat);
    }
    CHECK(warm_passes == 3 && warm_min_seen >= 800 && warm_irq_masked == 0 && warm_strobed == 0,
          "battery warm-up >= 800 ticks (%u)", warm_min_seen);
    battery_mode_expected = false;
    settings_defaults(&g_settings);
}

/* ---- Tests: scan timing record (ec-scan.md "Scan timing record") --------------------------------------- */

static void test_timing_record(void)
{
    boot();
    set_all_readings(180);
    uint16_t mat[5] = {0};
    CHECK(scan_timing.warm_min == 0xFFFF && scan_timing.off_last == 0xFFFF && scan_timing.passes == 0, "boot values");
    scan_pass(mat);
    const scan_timing_t *t = &scan_timing;
    CHECK(t->passes == 1 && t->off_last == 0xFFFF, "first pass: off time unknown (0xFFFF)");
    CHECK(t->warm_last >= 400 + 16 && t->warm_last < 460 && t->warm_min == t->warm_last && t->warm_max == t->warm_last,
          "warm-up record = t_on -> first ADSTART (includes discharge and settle): %u", t->warm_last);
    CHECK(t->pass_last > t->warm_last && t->pass_max == t->pass_last, "pass duration %u", t->pass_last);
    CHECK(t->pass_last < 5000u, "the pass fits the 1.25 ms period (5000 ticks): %u", t->pass_last);
    printf("host model: USB pass %u ticks (%u.%02u us), warm-up %u ticks, period %u ticks\n", t->pass_last,
           t->pass_last / 4u, (t->pass_last % 4u) * 25u, t->warm_last, scan_period_ticks(SCAN_RATE_INDEX_DEFAULT));
    for (int i = 0; i < 1000; i++) {
        host_model_step(); /* 250 µs with the op-amp off */
    }
    scan_pass(mat);
    CHECK(t->passes == 2 && t->off_last >= 1000 && t->off_last < 1010, "off time between passes %u", t->off_last);
    scan_diag_gap();
    scan_pass(mat);
    CHECK(t->off_last == 0xFFFF, "after a pause: 0xFFFF");
    eoc_fail_col = 3;
    eoc_fail_row = 0;
    scan_pass(mat);
    eoc_fail_col = eoc_fail_row = -1;
    CHECK(t->invalid == 1, "invalid samples counted (%u)", t->invalid);
    scan_diag_note_adc_timeout();
    CHECK(t->adc_timeouts == 1, "ADC-timeout passes counted");
    uint32_t passes = t->passes;
    scan_diag_request_reset();
    scan_pass(mat);
    CHECK(t->adc_timeouts == 0 && t->invalid == 0 && t->warm_min == t->warm_last && t->passes == passes + 1,
          "diagnostic reset: minimum, maxima, error counts cleared; passes keep counting");
}

/* ---- Tests: diagnostic record (calibration.md test vectors 6-7) ---------------------------------------- */

static void test_diag_record(void)
{
    boot();
    factory_tables(0xAAAA, 1667);
    keys_reset();
    scan_diag_init();
    scan_diag_collect = 1;
    const unsigned c = 3, r = 0, i = SCAN_CELL(3, 0), idx = 3 * 8 + 0;
    /* 6. latest / min / max */
    feed(c, r, 180);
    feed(c, r, 175);
    feed(c, r, 2700);
    feed(c, r, 190);
    CHECK(scan_diag_value(0, idx) == 190 && scan_diag_value(1, idx) == 175 && scan_diag_value(2, idx) == 2700,
          "vector 6: latest 190, min 175, max 2700");
    /* change count with T = 1847 already set */
    keys_reset();
    scan_diag_init();
    for (int k = 0; k < 16; k++) {
        feed(c, r, 180);
    }
    CHECK(KEY_T(i) == 1847, "T = 1847");
    scan_diag_init();
    feed(c, r, 100);
    feed(c, r, 1900);
    scan_decide(c, r, 0, false);
    CHECK(scan_diag_value(0, idx) == 1900 && scan_diag_value(1, idx) == 100, "an invalid sample changes nothing");
    feed(c, r, 1900);
    feed(c, r, 100);
    CHECK(scan_diag_value(7, idx) == 2, "vector 6: change count 2 (one press, one release), got %u",
          scan_diag_value(7, idx));
    /* SW5 OFF: nothing collected */
    scan_diag_collect = 0;
    feed(c, r, 3000);
    CHECK(scan_diag_value(2, idx) == 1900 && scan_diag_value(7, idx) == 4 - 2, "SW5 OFF: readings not collected");
    CHECK(scan_key_st[i] & SCAN_KEY_DOWN, "SW5 OFF: decisions unaffected");
    /* diagnostic reset, applied by the next pass (here with SW5 OFF, so no new sample is recorded) */
    set_all_readings(180);
    keys_reset();
    scan_diag_collect = 1;
    feed(c, r, 190);
    scan_diag_request_reset();
    m.gpio[0].IDR = 1u << 7; /* PA7 high = SW5 OFF */
    uint16_t mat[5] = {0};
    scan_pass(mat);
    CHECK(!scan_diag_collect, "the pass read SW5 OFF");
    CHECK(scan_diag_value(1, idx) == 0xFFFF && scan_diag_value(2, idx) == 0 && scan_diag_value(7, idx) == 0 &&
              scan_diag_value(0, idx) == 190,
          "vector 6: after a reset and no sample: min 0xFFFF, max 0, changes 0, latest unchanged");
    m.gpio[0].IDR = 0;
    scan_pass(mat);
    CHECK(scan_diag_collect && scan_diag_value(0, idx) == 180 && scan_diag_value(1, idx) == 180,
          "SW5 ON again: collected from the next pass");
    CHECK(scan_diag_value(1, 1) == 0xFFFF && scan_diag_value(2, 1) == 0 && scan_diag_value(6, 1) == 0,
          "unpopulated cell (0,1): the never-sampled values");

    /* 7. learned rest as reported */
    keys_reset();
    for (int k = 0; k < 16; k++) {
        feed(c, r, 900);
    }
    CHECK(scan_diag_value(5, idx) == 900 && scan_diag_value(6, idx) == 16 && scan_diag_value(3, idx) == 0 &&
              scan_diag_value(4, idx) == 0,
          "vector 7: rest 900 -> kind 5 = 900, kind 6 = 16, T = 0, kind 4 = 0");
    keys_reset();
    for (int k = 0; k < 10; k++) {
        feed(c, r, 900);
    }
    CHECK(scan_diag_value(5, idx) == 0 && scan_diag_value(6, idx) == 10, "vector 7: 10 samples -> kind 5 = 0, kind 6 = 10");
    CHECK(scan_diag_value(0, 15 * 8) == 0 && scan_diag_value(1, 5) == 0 && scan_diag_value(1, 127) == 0,
          "col >= 15 or row >= 5: 0 for every kind");
}

/* ---- Tests: chatter counters (usb.md 7.5 kinds 8-11, added 2026-12-01) ---------------------------------- */

/* A reading that settles at `ms`: an edge it starts is confirmed (reported) exactly at `ms`. */
static bool feed_at(uint32_t ms, unsigned col, unsigned row, uint16_t v)
{
    scan_pass_ms = ms - SCAN_RELEASE_MS;
    bool got = feed1(col, row, v);
    if (scan_key_st[SCAN_CELL(col, row)] & SCAN_KEY_PEND) {
        scan_pass_ms = ms;
        got = feed1(col, row, v);
    }
    return got;
}

/* Edge confirmation (2026-12-02; stock A2.49 under emulation confirms both edges too): no single reading changes
 * the reported state. T 1847: press line > 1847, release line <= 1797. */
static void test_edge_confirmation(void)
{
    boot();
    factory_tables(0xAAAA, 1667);
    keys_reset();
    const unsigned c = 3, r = 0, i = SCAN_CELL(3, 0);
    for (int k = 0; k < 16; k++) {
        feed_at(900u + (uint32_t)k, c, r, 180);
    }
    CHECK(KEY_T(i) == 1847, "T = 1847");
    scan_pass_ms = 1000;
    CHECK(feed1(c, r, 1900) == 0 && (scan_key_st[i] & SCAN_KEY_PEND), "one reading over the line: pending, not pressed");
    CHECK(feed1(c, r, 180) == 0 && !(scan_key_st[i] & SCAN_KEY_PEND), "a one-reading spike is never reported");
    CHECK(feed1(c, r, 1900) == 0 && feed1(c, r, 1848) == 1 && !(scan_key_st[i] & SCAN_KEY_PEND),
          "two readings over the line in a row: pressed on the second");
    CHECK(feed1(c, r, 1797) == 1 && (scan_key_st[i] & SCAN_KEY_PEND), "one reading under the release line: still down");
    CHECK(feed1(c, r, 1798) == 1 && !(scan_key_st[i] & SCAN_KEY_PEND), "back in the hysteresis band: release cancelled");
    scan_pass_ms = 1100;
    CHECK(feed1(c, r, 100) == 1, "release starts at 1100 ms");
    scan_pass_ms = 1119;
    CHECK(feed1(c, r, 100) == 1, "19 ms under the line: still down");
    scan_decide(c, r, 4000, false);
    CHECK((scan_key_st[i] & SCAN_KEY_PEND) && (scan_key_st[i] & SCAN_KEY_DOWN), "an invalid sample keeps it pending");
    scan_pass_ms = 1120;
    CHECK(feed1(c, r, 100) == 0 && !(scan_key_st[i] & (SCAN_KEY_PEND | SCAN_KEY_DOWN)), "20 ms under the line: released");
    /* across the 8-bit stamp wrap */
    CHECK(feed_at(0x1F0u, c, r, 1900) == 1, "pressed");
    scan_pass_ms = 0x1FAu;
    feed1(c, r, 100);
    scan_pass_ms = 0x20Du;
    CHECK(feed1(c, r, 100) == 1, "19 ms across the stamp wrap: still down");
    scan_pass_ms = 0x20Eu;
    CHECK(feed1(c, r, 100) == 0, "20 ms across the stamp wrap: released");

    /* The double seen on hardware (typing-check log, 2026-12-02): K reported down, up 1.7 ms later, down again
     * 0.9 ms after, then released 100 ms later. As readings at the 1.25 ms pass period: one press, one release. */
    uint8_t collect_was = scan_diag_collect;
    scan_diag_init();
    scan_diag_collect = 1;
    static const uint16_t k_seq[] = {180, 1900, 1900, 1700, 1900, 1900};
    unsigned edges = 0;
    bool prev = false;
    uint32_t t = 2000;
    for (unsigned k = 0; k < sizeof k_seq / sizeof k_seq[0]; k++, t++) {
        scan_pass_ms = t;
        bool now_down = feed1(c, r, k_seq[k]);
        edges += now_down != prev;
        prev = now_down;
    }
    for (unsigned k = 0; k < 80; k++, t++) {
        scan_pass_ms = t;
        bool now_down = feed1(c, r, 1900);
        edges += now_down != prev;
        prev = now_down;
    }
    for (unsigned k = 0; k < 30; k++, t++) {
        scan_pass_ms = t;
        bool now_down = feed1(c, r, 180);
        edges += now_down != prev;
        prev = now_down;
    }
    CHECK(edges == 2 && !prev && scan_diag_value(8, 3 * 8) == 0 && scan_diag_value(9, 3 * 8) == 0,
          "the one-pass dip mid-press: one press, one release, no short or quick (edges %u)", edges);
    scan_diag_collect = collect_was;
}

static void test_chatter_record(void)
{
    boot();
    factory_tables(0xAAAA, 1667);
    keys_reset();
    scan_diag_init();
    scan_diag_collect = 1;
    const unsigned c = 3, r = 0, i = SCAN_CELL(3, 0), idx = 3 * 8 + 0;
    CHECK(scan_diag_value(8, idx) == 0 && scan_diag_value(9, idx) == 0 && scan_diag_value(10, idx) == 0 &&
              scan_diag_value(11, idx) == 0xFFFF,
          "boot: kinds 8-11 = 0, 0, 0, 0xFFFF");
    for (int k = 0; k < 16; k++) {
        feed_at(900u + (uint32_t)k, c, r, 180);
    }
    CHECK(KEY_T(i) == 1847, "T = 1847");
    scan_diag_init();

    /* T 1847: press > 1847, release <= 1797 */
    CHECK(feed_at(1000, c, r, 1900) == 1, "press at 1000 ms");
    CHECK(scan_diag_value(9, idx) == 0, "the first press since boot is never a quick re-press");
    CHECK(feed_at(1010, c, r, 1700) == 0, "release at 1010 ms");
    CHECK(scan_diag_value(8, idx) == 1, "held 10 ms: a short press");
    CHECK(feed_at(1030, c, r, 1900) == 1 && scan_diag_value(9, idx) == 1, "pressed 20 ms after the release: quick");
    CHECK(feed_at(1031, c, r, 1800) == 1, "1800 > T - 50: stays down");
    CHECK(feed_at(1050, c, r, 1797) == 0 && scan_diag_value(8, idx) == 1, "held exactly 20 ms: not short");
    CHECK(feed_at(1080, c, r, 1848) == 1 && scan_diag_value(9, idx) == 1, "pressed exactly 30 ms after: not quick");
    CHECK(feed_at(1099, c, r, 100) == 0 && scan_diag_value(8, idx) == 2, "held 19 ms: short");
    CHECK(feed_at(1100, c, r, 1847) == 0, "1847 = T: stays up");
    scan_decide(c, r, 4000, false); /* an invalid sample changes nothing */
    CHECK(scan_diag_value(7, idx) == 6 && scan_diag_value(8, idx) == 2 && scan_diag_value(9, idx) == 1 &&
              scan_diag_value(10, idx) == 1847 && scan_diag_value(11, idx) == 1800,
          "changes 6, short 2, quick 1, max while up 1847, min while down 1800 (got %u %u %u %u %u)",
          scan_diag_value(7, idx), scan_diag_value(8, idx), scan_diag_value(9, idx), scan_diag_value(10, idx),
          scan_diag_value(11, idx));
    CHECK(scan_diag_value(1, idx) == 100 && scan_diag_value(2, idx) == 1900, "overall min/max unchanged in meaning");

    /* SW5 OFF: nothing collected, but the press is still timed; released with SW5 ON 5 ms later: short */
    scan_diag_collect = 0;
    feed_at(1200, c, r, 1900);
    feed_at(1201, c, r, 1798); /* down, below the 1800 seen with SW5 ON: not recorded */
    scan_diag_collect = 1;
    CHECK(feed_at(1205, c, r, 1900) == 1 && scan_diag_value(11, idx) == 1800, "SW5 OFF readings not recorded");
    CHECK(feed_at(1205, c, r, 100) == 0 && scan_diag_value(8, idx) == 3 && scan_diag_value(7, idx) == 7,
          "a press begun with SW5 OFF: timed from its start (short 3), only the release counted as a change");

    /* 32-bit millisecond wrap */
    CHECK(feed_at(0xFFFFFFF0u, c, r, 1900) == 1 && feed_at(0x00000002u, c, r, 100) == 0 && scan_diag_value(8, idx) == 4,
          "18 ms across the wrap: short");

    /* Saturation at 0xFFFF */
    scan_diag_short[i] = 0xFFFFu;
    scan_diag_quick[i] = 0xFFFFu;
    feed_at(10, c, r, 1900);
    feed_at(11, c, r, 100);
    CHECK(scan_diag_value(8, idx) == 0xFFFF && scan_diag_value(9, idx) == 0xFFFF, "kinds 8 and 9 saturate");

    /* 16-bit edge times (2026-12-02): aging every 16 s keeps a long age from wrapping into a short one */
    scan_diag_short[i] = 0u;
    scan_diag_quick[i] = 0u;
    feed_at(100000, c, r, 1900);
    feed_at(100005, c, r, 100);
    for (uint32_t t = 100005u; t <= 100005u + 65536u; t += 1000u) {
        scan_diag_age_edges(t);
    }
    CHECK(feed_at(100005u + 65536u + 10u, c, r, 1900) == 1 && scan_diag_value(9, idx) == 0,
          "pressed 65,546 ms after the release: not a quick re-press");
    feed_at(170000, c, r, 100);
    scan_diag_age_edges(170000);
    scan_diag_age_edges(170000u + 3u * 65536u); /* a long gap without passes: every edge pulled forward */
    CHECK(feed_at(170000u + 3u * 65536u + 2u, c, r, 1900) == 1 && scan_diag_value(9, idx) == 0,
          "after a gap of 3 x 65,536 ms + 2 ms: not a quick re-press");
    feed_at(370010, c, r, 100);
    CHECK(feed_at(370020, c, r, 1900) == 1 && scan_diag_value(9, idx) == 1, "10 ms after a release: quick");

    /* The fallback (no T) feeds the same counters */
    factory_tables(0, 0);
    keys_reset();
    const unsigned j = 4 * 8 + 0;
    for (int k = 0; k < 16; k++) {
        feed_at(2000, 4, 0, 900); /* rest 900: no T */
    }
    feed_at(2100, 4, 0, 2600);
    feed_at(2105, 4, 0, 2300);
    feed_at(2110, 4, 0, 2600);
    CHECK(KEY_T(SCAN_CELL(4, 0)) == 0 && scan_diag_value(8, j) == 1 && scan_diag_value(9, j) == 1 &&
              scan_diag_value(10, j) == 2300 && scan_diag_value(11, j) == 2600,
          "fallback key: short 1, quick 1, max up 2300, min down 2600");

    /* Diagnostic reset, applied by the next pass (SW5 OFF there, so nothing new is sampled) */
    scan_diag_request_reset();
    m.gpio[0].IDR = 1u << 7;
    uint16_t mat[5] = {0};
    scan_pass(mat);
    m.gpio[0].IDR = 0;
    CHECK(scan_diag_value(8, idx) == 0 && scan_diag_value(9, idx) == 0 && scan_diag_value(10, idx) == 0 &&
              scan_diag_value(11, idx) == 0xFFFF && scan_diag_value(11, j) == 0xFFFF,
          "after a reset: 0, 0, 0, 0xFFFF");
    CHECK(scan_diag_value(10, 1) == 0 && scan_diag_value(11, 1) == 0xFFFF && scan_diag_value(8, 1) == 0,
          "unpopulated cell (0,1): the never-sampled values");
    CHECK(scan_diag_value(11, 15 * 8) == 0 && scan_diag_value(11, 5) == 0, "col >= 15 or row >= 5: 0 for kind 11 too");

    /* Through whole passes on the register model: one key chattering at the 1.25 ms pass period */
    boot();
    keys_reset();
    scan_diag_init();
    set_all_readings(180);
    for (uint32_t k = 0; k < 20; k++) {
        scan_pass_ms = 5000u + k;
        scan_pass(mat);
    }
    const uint16_t seq[6] = {1900, 1900, 1700, 1900, 180, 180}; /* ¥ (13,4), T 1847 */
    for (uint32_t k = 0; k < 6; k++) {
        reading[13][4] = seq[k];
        scan_pass_ms = 5100u + (k * 5u) / 4u; /* 1.25 ms per pass */
        scan_pass(mat);
    }
    const unsigned yen = 13 * 8 + 4;
    /* Edge confirmation: the one-pass dip to 1700 and the 2.5 ms back at rest are not reported (before it: changes
     * 4, short 2, quick 1). The press is confirmed on its second pass; the release is still pending. */
    CHECK(scan_diag_value(7, yen) == 1 && scan_diag_value(8, yen) == 0 && scan_diag_value(9, yen) == 0 &&
              scan_diag_value(10, yen) == 1700 && scan_diag_value(11, yen) == 1900 && scan_diag_value(8, 0) == 0 &&
              scan_diag_value(10, 0) == 180 && (mat[4] & (1u << 13)),
          "passes: ¥ changes 1, short 0, quick 0, max up 1700, min down 1900, still down (the dip counts as up); Ctrl max up 180 (got %u %u %u %u %u)",
          scan_diag_value(7, yen), scan_diag_value(8, yen), scan_diag_value(9, yen), scan_diag_value(10, yen),
          scan_diag_value(11, yen));
}

/* ---- Tests: 0xF0 byte vectors (usb.md 15) ------------------------------------------------------------- */

static void f0(const uint8_t *req, unsigned len, uint8_t out[64])
{
    uint8_t q[64] = {0};
    memcpy(q, req, len);
    pfu_diag_reply(q, 64, out);
}

#define F0(out, ...)                                         \
    do {                                                     \
        static const uint8_t q_[] = {0xAA, 0xAA, 0xF0, __VA_ARGS__}; \
        f0(q_, sizeof q_, out);                              \
    } while (0)

static bool zero_from(const uint8_t *r, unsigned from)
{
    for (unsigned i = from; i < 64; i++) {
        if (r[i]) {
            return false;
        }
    }
    return true;
}

static void test_f0_vectors(void)
{
    boot();
    for (unsigned a = 0x1000; a < 0x1800; a++) {
        m.eeprom[a] = (uint8_t)(a * 7u + 3u);
    }
    uint8_t r[64];
    F0(r, 0x01, 0x03, 0x00, 0x10, 0x3A);
    CHECK(!memcmp(r, "\x55\x55\xF0\x00\x01\x3A", 6) && !memcmp(r + 6, m.eeprom + 0x1000, 58),
          "sub 1 0x1000 x 58: 55 55 F0 00 01 3A + the 58 bytes");
    F0(r, 0x01, 0x03, 0x06, 0x13, 0x3A);
    CHECK(r[3] == 0 && r[5] == 0x3A && !memcmp(r + 6, m.eeprom + 0x1306, 58), "0x1306 + 58 = 0x1340: accepted");
    F0(r, 0x01, 0x03, 0x07, 0x13, 0x3A);
    CHECK(!memcmp(r, "\x55\x55\xF0\x01\x01\x00", 6) && zero_from(r, 6), "0x1307 + 58: 55 55 F0 01 01 00");
    F0(r, 0x01, 0x03, 0x00, 0x17, 0x10);
    CHECK(!memcmp(r, "\x55\x55\xF0\x01\x01\x00", 6) && zero_from(r, 6), "tide keys at 0x1700: refused, nothing read");
    F0(r, 0x01, 0x03, 0xFF, 0x0F, 0x02);
    CHECK(r[3] == 1, "0x0FFF (below the tables): refused");
    F0(r, 0x01, 0x03, 0x00, 0x10, 0x3B);
    CHECK(!memcmp(r, "\x55\x55\xF0\x01\x01\x00", 6), "59 bytes: refused");

    /* Ctrl with T = 2194 and F1 = 1926 */
    eeprom_w16(SCAN_FACTORY_VALID_ADDR, SCAN_FACTORY_VALID);
    eeprom_w16(SCAN_FACTORY_F1_ADDR, 1926);
    keys_reset();
    for (int k = 0; k < 16; k++) {
        feed(0, 0, 268);
    }
    CHECK(KEY_T(0) == 2194, "Ctrl T = 2194");
    F0(r, 0x02, 0x03, 0x03, 0x00, 0x01);
    CHECK(!memcmp(r, "\x55\x55\xF0\x00\x02\x02\x92\x08", 8) && zero_from(r, 8), "kind 3 index 0 = 92 08");
    F0(r, 0x02, 0x03, 0x04, 0x00, 0x01);
    CHECK(r[6] == 0x0C && r[7] == 0x01, "kind 4 = 0C 01 (268)");
    F0(r, 0x02, 0x03, 0x05, 0x00, 0x01);
    CHECK(r[6] == 0x0C && r[7] == 0x01, "kind 5 = 268");

    F0(r, 0x02, 0x03, 0x03, 0x74, 0x0C);
    bool col15 = true;
    for (unsigned k = 4; k < 12; k++) {
        col15 &= r[6 + 2 * k] == 0 && r[7 + 2 * k] == 0;
    }
    CHECK(r[3] == 0 && r[4] == 2 && r[5] == 0x18 && col15 && zero_from(r, 6 + 0x18), "kind 3, 116-127: n = 0x18, col 15 = 0");
    F0(r, 0x02, 0x03, 0x03, 0x75, 0x0C);
    CHECK(!memcmp(r, "\x55\x55\xF0\x01\x02\x00", 6) && zero_from(r, 6), "117 + 12 > 128: 55 55 F0 01 02 00");
    F0(r, 0x02, 0x03, 0x0B, 0x00, 0x01);
    CHECK(!memcmp(r, "\x55\x55\xF0\x00\x02\x02\xFF\xFF", 8) && zero_from(r, 8),
          "kind 11 (lowest while down), Ctrl never down: FF FF");
    F0(r, 0x02, 0x03, 0x0A, 0x00, 0x01);
    CHECK(r[3] == 0 && r[6] == 0x0C && r[7] == 0x01, "kind 10 (highest while up) = 268");
    F0(r, 0x02, 0x03, 0x08, 0x00, 0x1D);
    CHECK(r[3] == 0 && r[5] == 58, "kind 8: accepted, 29 values");
    F0(r, 0x02, 0x03, 0x0C, 0x00, 0x01);
    CHECK(!memcmp(r, "\x55\x55\xF0\x01\x02\x00", 6) && zero_from(r, 6), "kind 12: status 1");
    F0(r, 0x02, 0x03, 0x00, 0x00, 0x1E);
    CHECK(r[3] == 1, "cnt 30: status 1");
    F0(r, 0x02, 0x03, 0x00, 0x00, 0x1D);
    CHECK(r[3] == 0 && r[5] == 58, "cnt 29: 58 bytes");

    F0(r, 0x03, 0x00);
    CHECK(!memcmp(r, "\x55\x55\xF0\x00\x03\x00", 6) && zero_from(r, 6), "reset: 55 55 F0 00 03 00");
    m.gpio[0].IDR = 1u << 7; /* the reset is applied by the next pass; SW5 OFF so nothing is sampled into it */
    uint16_t mat[5] = {0};
    scan_pass(mat);
    m.gpio[0].IDR = 0;
    F0(r, 0x02, 0x03, 0x01, 0x00, 0x01);
    CHECK(r[6] == 0xFF && r[7] == 0xFF, "kind 1 for a key not sampled since the reset: FF FF");

    set_all_readings(180);
    scan_pass(mat);
    F0(r, 0x04, 0x00);
    uint16_t wmin = (uint16_t)(r[8] | r[9] << 8);
    CHECK(!memcmp(r, "\x55\x55\xF0\x00\x04\x16", 6) && zero_from(r, 6 + 22), "timing: 55 55 F0 00 04 16 + 22 bytes");
    CHECK(wmin >= 400, "timing: minimum warm-up >= 400 ticks at 1 kHz on USB (%u)", wmin);
    CHECK(r[6 + 20] == 0 && r[6 + 21] == 4, "timing: USB, rate index 4");
    uint32_t passes = (uint32_t)r[22] | (uint32_t)r[23] << 8 | (uint32_t)r[24] << 16 | (uint32_t)r[25] << 24;
    CHECK(passes == scan_timing.passes && passes >= 2, "timing: completed passes (%u)", passes);

    /* sub 0x05: the radio record, 56 bytes as rrec_read gives them; sub 0x03 cleared it */
    rrec.d.pulses = 77;
    rrec_mark();
    F0(r, 0x05, 0x00);
    uint8_t want[56];
    rrec_read(want, rrec_now());
    CHECK(!memcmp(r, "\x55\x55\xF0\x00\x05\x38", 6) && !memcmp(r + 6, want, 56) && r[16] == 77 && zero_from(r, 62),
          "sub 5: 55 55 F0 00 05 38 + the 56 record bytes");
    F0(r, 0x03, 0x00);
    F0(r, 0x05, 0x00);
    CHECK(r[6] == 1 && r[16] == 0 && r[17] == 0 && r[6 + 28] == 0xFF, "sub 3 clears the radio record (version 1, profile none)");
    F0(r, 0x05, 0x01, 0x00);
    CHECK(!memcmp(r, "\x55\x55\xF0\x01\x05\x00", 6), "sub 5 with len 1: status 1, sub echoed");
    /* sub 0x06: the request log, 58 bytes as rlog_read gives them (the reply fills all 64 bytes) */
    rlog_put(RLOG_KEY_PROFILE, 0x02, 0x1234u);
    rlog_refused(0x23, 0x1300u);
    F0(r, 0x06, 0x00);
    uint8_t wantlog[58];
    rlog_read(wantlog);
    CHECK(!memcmp(r, "\x55\x55\xF0\x00\x06\x3A", 6) && !memcmp(r + 6, wantlog, 58) && r[6] == 2 && r[8] == 1 &&
              r[10] == 0x10 && r[11] == 0x02 && r[12] == 0x12 && r[13] == 0x21 && r[14] == 0x23 && r[15] == 0x13,
          "sub 6: 55 55 F0 00 06 3A + the 58 log bytes");
    F0(r, 0x03, 0x00);
    F0(r, 0x06, 0x00);
    CHECK(r[3] == 0 && r[6] == 0 && r[8] == 0 && r[10] == 0, "sub 3 clears the request log");
    F0(r, 0x06, 0x01, 0x00);
    CHECK(!memcmp(r, "\x55\x55\xF0\x01\x06\x00", 6), "sub 6 with len 1: status 1, sub echoed");
    F0(r, 0x07, 0x00);
    CHECK(!memcmp(r, "\x55\x55\xF0\x00\x07\x0A", 6), "sub 7: the 10 stack bytes");
    F0(r, 0x07, 0x01, 0x00);
    CHECK(!memcmp(r, "\x55\x55\xF0\x01\x07\x00", 6), "sub 7 with len 1: status 1, sub echoed");
    F0(r, 0x08, 0x00);
    CHECK(!memcmp(r, "\x55\x55\xF0\x01\x08\x00", 6), "sub 8: status 1, sub echoed");
    F0(r, 0x04, 0x01, 0x00);
    CHECK(!memcmp(r, "\x55\x55\xF0\x01\x04\x00", 6), "sub 4 with len 1: status 1, sub echoed");
    uint8_t shortq[6] = {0xAA, 0xAA, 0xF0, 0x01, 0x03, 0x00};
    pfu_diag_reply(shortq, 6, r);
    CHECK(r[3] == 1, "payload cut short by the transfer: status 1");
}

/* `serve`: a model keyboard for the old tools/calib.py (tests/test_calib_compat in run_tests.py). Hex requests in
 * on stdin (64 bytes, one per line), hex replies out. 0x02 is answered with a fake serial; 0xF0 by pfu_diag. */
/* A pass whose edges settle at `ms` (as feed_at): one pass SCAN_RELEASE_MS before, a second at `ms` if pending. */
static void pass_at(uint16_t *mat, uint32_t ms)
{
    scan_pass_ms = ms - SCAN_RELEASE_MS;
    scan_pass(mat);
    for (unsigned i = 0; i < SCAN_CELLS; i++) {
        if (scan_key_st[i] & SCAN_KEY_PEND) {
            scan_pass_ms = ms;
            scan_pass(mat);
            return;
        }
    }
}

static int serve(void)
{
    boot();
    for (unsigned k = 0; k < 128; k++) {
        eeprom_w16(0x08081000u + 2 * k, (uint16_t)(1000 + k));       /* T0 */
        eeprom_w16(SCAN_FACTORY_F1_ADDR + 2 * k, (uint16_t)(1600 + k)); /* F1 */
        eeprom_w16(0x08081200u + 2 * k, (uint16_t)(-k));              /* T2, signed */
    }
    for (unsigned a = 0x1300; a < 0x1340; a++) {
        m.eeprom[a] = (uint8_t)a;
    }
    eeprom_w16(SCAN_FACTORY_VALID_ADDR, 0xAAAA);
    for (unsigned c = 0; c < SCAN_COLS; c++) {
        for (unsigned r = 0; r < SCAN_ROWS; r++) {
            reading[c][r] = (uint16_t)(100 + c * 8 + r);
        }
    }
    uint16_t mat[5] = {0};
    for (int i = 0; i < 20; i++) {
        scan_pass_ms = (uint32_t)i;
        scan_pass(mat);
    }
    reading[0][0] = 3000; /* Ctrl: one press and one release, 100 ms apart */
    pass_at(mat, 100);
    reading[0][0] = 100;
    pass_at(mat, 200);
    /* A (col 3 row 0, index 24, T 1748) chatters (tools/calib.py chatter): a 5 ms press, a re-press 15 ms later,
     * held down at 1750, released after 80 ms, then up at 1745 (3 below T). */
    static const struct { uint32_t ms; uint16_t v; } a_seq[7] = {
        {300, 1800}, {305, 1600}, {320, 1800}, {330, 1750}, {400, 1600}, {410, 1745}, {420, 124}};
    for (unsigned k = 0; k < 7; k++) {
        reading[3][0] = a_seq[k].v;
        pass_at(mat, a_seq[k].ms);
    }
    /* A radio record that survived one reset (tools/calib.py radio, run_tests.py): first boot from power-on, a
     * stalled link, the firmware's reset for an unresponsive radio, the boot after it. */
    memset(&rrec, 0xA5, sizeof rrec);
    rrec_power = 1u;
    rrec_output = 1u;
    rrec_boot(0x0C000000u, 0u); /* POR + PIN, record garbage: cleared */
    rrec.d.exchanges = 100;
    rrec.d.suppressed = 7;
    rrec.d.timeouts = 2;
    rrec.d.spi_errors = 1;
    rrec.d.overflows = 3;
    rrec.d.queued = 50;
    rrec.d.fetched = 45;
    rrec.d.last_cmd = 0x02;
    rrec.d.last_notify = 0x13;
    rrec.d.link_state = 3;
    rrec.d.output = 1;
    rrec.d.profile = 1;
    rrec.d.flags = RREC_F_CONNECTED | RREC_F_HELLO | RREC_F_STOP_SEEN;
    static const uint8_t evs[9] = {1, 2, 3, 4, 5, 8, 5, 5, 6};
    for (unsigned i = 0; i < 9; i++) {
        rrec_event(evs[i], 140000u + 1000u * i);
    }
    rrec_rx_byte(145000u);
    rrec.d.pulses = 40;
    rrec_pre_reset(PLATFORM_RESET_RADIO, 148000u); /* 3000 ms since the last byte */
    rrec_power = 1u;
    rrec_boot(0x1C000000u, 0u); /* SFT is new */
    rrec_clock = 5000u;
    /* A request log (tools/calib.py requests, run_tests.py): 20 entries, so the ring has wrapped (the first two,
     * 0x41/0x00 at 0 ms and 0x40/0x00, are gone): an idle pending, profile keys refused, the stale mark. */
    static const uint8_t lg[20][2] = {
        {0x41, 0x00}, {0x40, 0x00}, {0x41, 0x01}, {0x40, 0x01}, {0x20, 0x01}, {0x22, 0x01}, {0x23, 0x01},
        {0x30, 0x13}, {0x41, 0x00}, {0x20, 0x03}, {0x10, 0x02}, {0x21, 0x23}, {0x10, 0x0D}, {0x21, 0x23},
        {0x25, 0x03}, {0x11, 0x0B}, {0x24, 0x03}, {0x31, 0x01}, {0x21, 0x10}, {0x21, 0x30},
    };
    for (unsigned i = 0; i < 20; i++) {
        if (lg[i][0] == 0x21) {
            rlog_refused(lg[i][1], 256u * (10u + i));
        } else {
            rlog_put(lg[i][0], lg[i][1], 256u * (10u + i));
        }
    }
    char line[512];
    while (fgets(line, sizeof line, stdin)) {
        uint8_t q[64] = {0}, out[64] = {0};
        unsigned n = 0, v;
        char *p = line;
        int used;
        while (n < 64 && sscanf(p, "%2x%n", &v, &used) == 1) {
            q[n++] = (uint8_t)v;
            p += used;
        }
        if (n >= 3 && q[2] == 0x02) {
            static const char ser[] = "HOSTMODEL0000001";
            out[0] = 0x55;
            out[1] = 0x55;
            out[2] = 0x02;
            out[5] = 0x39;
            memcpy(out + 30, ser, 16);
        } else if (n >= 3 && q[2] == 0xF0) {
            pfu_diag_reply(q, 64, out);
        } else {
            out[0] = 0x55;
            out[1] = 0x55;
            out[2] = 0x99;
            out[3] = 0x01;
        }
        for (unsigned i = 0; i < 64; i++) {
            printf("%02x", out[i]);
        }
        printf("\n");
        fflush(stdout);
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "serve")) {
        return serve();
    }
    test_tables();
    test_timer_math();
    test_oversampling_rule();
    test_publishing();
    test_factory_rule();
    test_classic_table();
    test_no_rapid_trigger();
    test_settings_record();
    test_init();
    test_pass_order_and_timing();
    test_pass_decisions();
    test_battery_and_oversampling();
    test_adc_timeouts();
    test_sensor_power();
    test_warmup();
    test_timing_record();
    test_diag_record();
    test_chatter_record();
    test_edge_confirmation();
    test_f0_vectors();
    printf("host scan tests: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
