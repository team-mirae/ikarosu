/*
 * RAM-resident part of the EC scan (archived-docs/20261202/spec/ec-scan.md "One scan pass", "State and lifetime";
 * calibration.md "Decision order"). Placed in .RamFunc and compiled without LTO, so the scan keeps its timing
 * while flash fetches stall during data-EEPROM programming. Nothing here calls flash code: no library calls,
 * no division, only register and RAM accesses (tools/check_ramcode.py checks it). Since 2026-12-01 the op-amp
enable, its warm-up, the op-amp disable and the diagnostic record are here too, so t_on is exact and the record is
written only from RAM.
 *
 * SPDX-License-Identifier: MIT
 */
#include "scan_internal.h"

#include "cm0plus.h"
#include "settings_record.h"

/* ---- Tables, in RAM (.data): row strobe masks and the JIS populated map (ec-scan.md, test vector 1) ---- */

uint16_t scan_row_mask[SCAN_ROWS] = {0x0001u, 0x0002u, 0x0004u, 0x0400u, 0x0800u};
uint8_t scan_populated[SCAN_COLS] = {0x1Du, 0x1Bu, 0x1Du, 0x1Fu, 0x1Du, 0x1Du, 0x1Fu, 0x1Du,
                                     0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu};

uint16_t scan_key_val[SCAN_CELLS];
uint8_t scan_key_st[SCAN_CELLS];
uint8_t scan_key_rel[SCAN_CELLS];
uint32_t scan_scale[SCAN_CELLS];
scan_params_t scan_params;

/* Diagnostic record (usb.md 7.5); minimum starts at 0xFFFF (scan_diag_init). */
uint16_t scan_diag_latest[SCAN_CELLS];
uint16_t scan_diag_min[SCAN_CELLS];
uint16_t scan_diag_max[SCAN_CELLS];
uint16_t scan_diag_changes[SCAN_CELLS];
uint16_t scan_diag_short[SCAN_CELLS];
uint16_t scan_diag_quick[SCAN_CELLS];
uint16_t scan_diag_up_max[SCAN_CELLS];
uint16_t scan_diag_down_min[SCAN_CELLS];
uint16_t scan_diag_edge_ms[SCAN_CELLS];
uint32_t scan_pass_ms;
uint8_t scan_diag_collect;
scan_timing_t scan_timing;
volatile uint8_t scan_diag_reset_req;

static inline uint16_t tim_now(void) { return (uint16_t)TIM2->CNT; }

/* Busy-wait until `ticks` 4 MHz ticks have passed since `ref` (16-bit wrap-safe). */
#define WAIT_TICKS_SINCE(ref, ticks)                                \
    do {                                                            \
        while ((uint16_t)(tim_now() - (ref)) < (uint16_t)(ticks)) { \
            SCAN_HW_SYNC();                                         \
        }                                                           \
    } while (0)

/* ---- Decision (calibration.md) -------------------------------------------------------------------- */

static inline uint16_t eeprom16(uint32_t addr) { return *PERIPH(const volatile uint16_t, addr); }

/* Rest learner (calibration.md "Rest learner and factory threshold"): the 16th valid sample fixes T, which then
 * replaces the rest sum in scan_key_val[i] (SCAN_KEY_TSET). Returns the new state byte (the caller stores it). */
static inline uint8_t rest_learn(unsigned i, uint8_t st, unsigned col, unsigned row, uint16_t reading)
{
    unsigned n = st & SCAN_KEY_NMASK;
    if (n >= SCAN_REST_SAMPLES) {
        return st;
    }
    uint16_t sum = (uint16_t)(scan_key_val[i] + reading);
    st++;
    if (n + 1u == SCAN_REST_SAMPLES) {
        uint16_t rest = (uint16_t)(sum >> 4);
        int16_t f1 = (int16_t)eeprom16(SCAN_FACTORY_F1_ADDR + 2u * SCAN_FACTORY_INDEX(col, row));
        if (eeprom16(SCAN_FACTORY_VALID_ADDR) == SCAN_FACTORY_VALID && rest <= SCAN_REST_MAX && f1 >= SCAN_F1_MIN &&
            f1 <= SCAN_F1_MAX) {
            sum = (uint16_t)(rest + (uint16_t)f1);
            st |= SCAN_KEY_TSET;
        }
    }
    scan_key_val[i] = sum;
    __asm volatile("" ::: "memory"); /* the value is stored before the state that tells what it is (kind 5) */
    return st;
}

static inline __attribute__((always_inline)) void sat_inc16(uint16_t *c)
{
    if (*c != 0xFFFFu) {
        (*c)++;
    }
}

/* A logical-state change (rare next to the per-sample work above it): the change count and the chatter counters
 * (usb.md 7.5 kinds 7-9). The edge time is kept whatever SW5 says; the counters only while it is ON. */
static inline __attribute__((always_inline)) void diag_edge(unsigned i, bool pressed)
{
    uint16_t now = (uint16_t)scan_pass_ms;
    uint16_t since = (uint16_t)(now - scan_diag_edge_ms[i]); /* since the release (press) or the press (release) */
    scan_diag_edge_ms[i] = now;
    if (!scan_diag_collect) {
        return;
    }
    sat_inc16(&scan_diag_changes[i]);
    if (pressed) {
        if (since < SCAN_DIAG_QUICK_MS) {
            sat_inc16(&scan_diag_quick[i]);
        }
    } else if (since < SCAN_DIAG_SHORT_MS) {
        sat_inc16(&scan_diag_short[i]);
    }
}

/* Always inlined: a separate copy would land in flash (.text), which RAM code must not call. */
static inline __attribute__((always_inline)) bool decide_valid(unsigned i, unsigned col, unsigned row,
                                                               uint16_t reading)
{
    uint8_t st = rest_learn(i, scan_key_st[i], col, row, reading);
    bool down = (st & SCAN_KEY_DOWN) != 0u;
    bool pressed;
    if (st & SCAN_KEY_TSET) {
        uint16_t t = scan_key_val[i];
        pressed = down ? reading > (uint16_t)(t - SCAN_HYSTERESIS) : reading > t;
    } else {
        const scan_params_t *p = &scan_params;
        uint16_t base = g_settings.baseline[i];
        uint16_t v = 0u;
        if (reading > base) {
            uint32_t tr = ((uint32_t)(reading - base) * scan_scale[i]) >> 16;
            v = tr > 1000u ? 1000u : (uint16_t)tr;
        }
        pressed = down ? !(v <= p->release_point) : (v >= p->press_point);
    }
    /* Edge confirmation (SCAN_KEY_PEND): a single reading never changes the reported state. */
    if (pressed == down) {
        st &= (uint8_t)~SCAN_KEY_PEND; /* on the held side: any pending edge is cancelled */
    } else if (!(st & SCAN_KEY_PEND)) {
        st |= SCAN_KEY_PEND; /* first reading across the line */
        scan_key_rel[i] = (uint8_t)scan_pass_ms;
        pressed = down;
    } else if (!down || (uint8_t)((uint8_t)scan_pass_ms - scan_key_rel[i]) >= SCAN_RELEASE_MS) {
        st = (uint8_t)((st & ~SCAN_KEY_PEND) ^ SCAN_KEY_DOWN); /* confirmed: press on the 2nd reading, release after 20 ms */
    } else {
        pressed = down; /* release not yet confirmed */
    }
    scan_key_st[i] = st;
    return pressed;
}

SCAN_RAMFUNC bool scan_decide(unsigned col, unsigned row, uint16_t reading, bool valid)
{
    unsigned i = SCAN_CELL(col, row);
    bool before = (scan_key_st[i] & SCAN_KEY_DOWN) != 0u;
    if (!valid) {
        return before; /* invalid sample: nothing changes, the diagnostic record included */
    }
    bool after = decide_valid(i, col, row, reading);

    /* Diagnostic record (calibration.md, revised 2026-12-01): only while SW5 is ON (usb.md 7.5). Per sample: the
     * overall minimum and maximum, plus one side's extreme by the state this reading was decided into (kind 10 while
     * up, kind 11 while down). */
    if (scan_diag_collect) {
        scan_diag_latest[i] = reading;
        if (reading < scan_diag_min[i]) {
            scan_diag_min[i] = reading;
        }
        if (reading > scan_diag_max[i]) {
            scan_diag_max[i] = reading;
        }
        /* by the side of the line the reading fell on: a pending edge's readings count for the new side */
        if (after != ((scan_key_st[i] & SCAN_KEY_PEND) != 0u)) {
            if (reading < scan_diag_down_min[i]) {
                scan_diag_down_min[i] = reading;
            }
        } else if (reading > scan_diag_up_max[i]) {
            scan_diag_up_max[i] = reading;
        }
    }
    if (after != before) {
        diag_edge(i, after);
    }
    return after;
}

static inline uint16_t sat_add16(uint16_t a, uint16_t b)
{
    uint32_t s = (uint32_t)a + b;
    return s > 0xFFFFu ? 0xFFFFu : (uint16_t)s;
}

SCAN_RAMFUNC void scan_diag_note_adc_timeout(void) { scan_timing.adc_timeouts = sat_add16(scan_timing.adc_timeouts, 1u); }

/* ---- The pass ----------------------------------------------------------------------------------------- */

static inline bool set_bit(uint16_t *matrix, unsigned col, unsigned row, bool down)
{
    uint16_t old = matrix[row];
    uint16_t bit = (uint16_t)(1u << col);
    uint16_t nw = down ? (uint16_t)(old | bit) : (uint16_t)(old & ~bit);
    matrix[row] = nw;
    return nw != old;
}

SCAN_RAMFUNC unsigned scan_pass_cells(uint16_t *matrix, bool battery)
{
    gpio_regs_t *pb = GPIOB;
    gpio_regs_t *pc = GPIOC;
    adc_regs_t *adc = ADC1;
    const uint16_t discharge = battery ? SCAN_BAT_DISCHARGE_TICKS : SCAN_USB_DISCHARGE_TICKS;
    const uint16_t settle = battery ? SCAN_BAT_SETTLE_TICKS : SCAN_USB_SETTLE_TICKS;
    const uint16_t warmup = battery ? SCAN_BAT_WARMUP_TICKS : SCAN_USB_WARMUP_TICKS;
    bool changed = false;
    bool have_pending = false, pend_valid = false;
    uint8_t pend_col = 0u, pend_row = 0u;
    uint16_t pend_val = 0u;
    uint16_t last_release = 0u;
    bool first_cell = true;
    uint16_t t_first = 0u;
    uint16_t invalid = 0u;
    uint8_t timeouts = 0u; /* cells in a row whose ADC wait timed out */

    /* Diagnostics: SW5 (PA7, active low) decides whether this pass's readings are recorded (a pending reset was
     * applied by scan_pass, in flash, before this call). */
    scan_diag_collect = (GPIOA->IDR & (1u << SCAN_DIP_SW5_PIN)) ? 0u : 1u;

    /* Start of pass 4: all rows high, op-amp on (t_on), PC6 high, PB15 low. */
    pb->BSRR = SCAN_ROW_PINS_MASK;
    SCAN_HW_SYNC();
    pc->BSRR = SCAN_PC_OPAMP | SCAN_PC_SELA;
    SCAN_HW_SYNC();
    const uint16_t t_on = tim_now(); /* read after the write: never earlier than the op-amp enable */
    pb->BRR = SCAN_PB_SELB;
    SCAN_HW_SYNC();

    /* Start of pass 6 (revised 2026-12-01 after the hardware failure): op-amp warm-up, a minimum measured from t_on
     * with interrupts on, the same on every pass. Only then column 0's address and the first cell. */
    WAIT_TICKS_SINCE(t_on, warmup);

    for (unsigned col = 0; col < SCAN_COLS; col++) {
        uint8_t populated = scan_populated[col];
        if (col == 8u) {
            pc->BRR = SCAN_PC_SELA; /* PC6 low, then PB15 high */
            SCAN_HW_SYNC();
            pb->BSRR = SCAN_PB_SELB;
            SCAN_HW_SYNC();
        }
        uint32_t a = col & 7u;
        pb->BSRR = (a << SCAN_MUX_ADDR_POS) | ((~a & 7u) << (SCAN_MUX_ADDR_POS + 16u)); /* one atomic write */
        SCAN_HW_SYNC();
        last_release = tim_now();

        for (unsigned row = 0; row < SCAN_ROWS; row++) {
            if (!(populated & (1u << row))) {
                continue;
            }
            /* 1. Discharge on. */
            pc->BSRR = SCAN_PC_DISCHARGE;
            SCAN_HW_SYNC();
            uint16_t t_d = tim_now();

            /* 2. Decide the previous cell while the capacitor discharges (interrupts on). */
            if (have_pending) {
                changed |= set_bit(matrix, pend_col, pend_row, scan_decide(pend_col, pend_row, pend_val, pend_valid));
            }

            /* 3. Discharge time. */
            uint16_t ref = battery ? last_release : t_d;
            WAIT_TICKS_SINCE(ref, discharge);

            /* 4-5. Masked: discharge off, strobe. */
            uint32_t pm = cpu_primask_get();
            cpu_irq_disable();
            pc->BRR = SCAN_PC_DISCHARGE;
            SCAN_HW_SYNC();
            uint16_t strobe = scan_row_mask[row];
            pb->BRR = strobe;
            SCAN_HW_SYNC();
            uint16_t t_r = tim_now();

            /* 6. ADC idle (ADSTP clear), bounded. A dead ADC is not polled again this pass. */
            bool valid = timeouts < SCAN_DEAD_CELLS;
            uint32_t n = SCAN_CELL_POLLS;
            while (valid && (adc->CR & ADC_CR_ADSTP)) {
                SCAN_HW_SYNC();
                if (--n == 0u) {
                    valid = false;
                    break;
                }
            }

            /* 7. Row settle. */
            WAIT_TICKS_SINCE(t_r, settle);

            /* 8-9. Convert. */
            uint16_t val = 0u;
            if (first_cell) {
                t_first = tim_now(); /* the first cell's ADSTART (or where it would be, if invalid) */
            }
            if (valid) {
                adc->ISR = ADC_ISR_EOC;
                SCAN_HW_SYNC();
                adc->CR = (adc->CR & ADC_CR_ADVREGEN) | ADC_CR_ADSTART;
                SCAN_HW_SYNC();
                if (battery) {
                    cpu_primask_set(pm); /* the radio's SPI interrupts may run during the conversion */
                }
                n = SCAN_CELL_POLLS;
                while (!(adc->ISR & ADC_ISR_EOC)) {
                    SCAN_HW_SYNC();
                    if (--n == 0u) {
                        valid = false;
                        break;
                    }
                }
                if (valid) {
                    val = (uint16_t)(adc->DR & 0x0FFFu);
                }
            }

            /* 10. Release, interrupts back. */
            pb->BSRR = strobe;
            SCAN_HW_SYNC();
            cpu_primask_set(pm);

            /* 11. */
            first_cell = false;
            if (!valid) {
                invalid++;
                if (timeouts < SCAN_DEAD_CELLS) {
                    timeouts++;
                }
            } else {
                timeouts = 0u;
            }
            last_release = tim_now();
            have_pending = true;
            pend_col = (uint8_t)col;
            pend_row = (uint8_t)row;
            pend_val = val;
            pend_valid = valid;
        }
    }
    if (have_pending) {
        changed |= set_bit(matrix, pend_col, pend_row, scan_decide(pend_col, pend_row, pend_val, pend_valid));
    }

    /* End of pass 2: op-amp off. */
    pc->BRR = SCAN_PC_OPAMP;
    SCAN_HW_SYNC();
    const uint16_t t_off = tim_now();

    /* Scan timing record (ec-scan.md, revised 2026-12-01), outside every masked window. */
    scan_timing_t *tr = &scan_timing;
    uint16_t warm = (uint16_t)(t_first - t_on);
    uint16_t dur = (uint16_t)(t_off - t_on);
    tr->off_last = tr->prev_off_valid ? (uint16_t)(t_on - tr->prev_off) : 0xFFFFu;
    tr->prev_off = t_off;
    tr->prev_off_valid = 1u;
    tr->warm_last = warm;
    if (warm < tr->warm_min) {
        tr->warm_min = warm;
    }
    if (warm > tr->warm_max) {
        tr->warm_max = warm;
    }
    tr->pass_last = dur;
    if (dur > tr->pass_max) {
        tr->pass_max = dur;
    }
    tr->invalid = sat_add16(tr->invalid, invalid);
    tr->passes++;
    return (changed ? SCAN_CELLS_CHANGED : 0u) | (timeouts >= SCAN_DEAD_CELLS ? SCAN_CELLS_ADC_DEAD : 0u);
}
