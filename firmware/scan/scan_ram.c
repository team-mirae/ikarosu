/*
 * RAM-resident part of the EC scan (docs/spec/ec-scan.md "One scan pass", "State and lifetime";
 * calibration.md "Decision order"). Placed in .RamFunc and compiled without LTO, so the scan keeps its timing
 * while flash fetches stall during data-EEPROM programming. Nothing here calls flash code: no library calls,
 * no division, only register and RAM accesses (tools/check_ramcode.py checks it).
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

scan_key_t scan_keys[SCAN_CELLS];
uint32_t scan_scale[SCAN_CELLS];
scan_params_t scan_params;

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

/* Rest learner (calibration.md "Rest learner and factory threshold"): the 16th valid sample fixes T. */
static inline void rest_learn(scan_key_t *k, unsigned col, unsigned row, uint16_t reading)
{
    if (k->rest_n >= SCAN_REST_SAMPLES) {
        return;
    }
    k->rest_sum = (uint16_t)(k->rest_sum + reading);
    if (++k->rest_n < SCAN_REST_SAMPLES) {
        return;
    }
    uint16_t rest = (uint16_t)(k->rest_sum >> 4); /* / 16, rounded down */
    int16_t f1 = (int16_t)eeprom16(SCAN_FACTORY_F1_ADDR + 2u * SCAN_FACTORY_INDEX(col, row));
    if (eeprom16(SCAN_FACTORY_VALID_ADDR) == SCAN_FACTORY_VALID && rest <= SCAN_REST_MAX && f1 >= SCAN_F1_MIN &&
        f1 <= SCAN_F1_MAX) {
        k->threshold = (uint16_t)(rest + (uint16_t)f1);
    }
}

/* Rapid trigger (calibration.md "Fallback: rapid trigger"), travel v already capped at 1000. */
static inline bool rapid_trigger(scan_key_t *k, uint16_t v, const scan_params_t *p)
{
    uint16_t anchor = v < p->dead_edge ? v : p->dead_edge;
    if (v <= p->reset_zone) {
        k->flags = 0u;
        k->extreme = v;
    } else if (!(k->flags & SCAN_KEY_LATCHED)) {
        if (v >= p->actuation) {
            k->flags = SCAN_KEY_LATCHED | SCAN_KEY_DOWN;
            k->extreme = anchor;
        } else {
            k->flags = 0u;
            k->extreme = v;
        }
    } else if (k->flags & SCAN_KEY_DOWN) {
        if (k->extreme > p->dead_edge) {
            k->extreme = p->dead_edge;
        }
        if (anchor > k->extreme) {
            k->extreme = anchor;
        } else if ((uint16_t)(k->extreme - v) >= p->rt_release && k->extreme >= v) {
            k->flags = SCAN_KEY_LATCHED;
            k->extreme = v;
        }
    } else {
        if (v < k->extreme) {
            k->extreme = v;
        } else if ((uint16_t)(v - k->extreme) >= p->rt_press) {
            k->flags = SCAN_KEY_LATCHED | SCAN_KEY_DOWN;
            k->extreme = anchor;
        }
    }
    return (k->flags & SCAN_KEY_DOWN) != 0u;
}

SCAN_RAMFUNC bool scan_decide(unsigned col, unsigned row, uint16_t reading, bool valid)
{
    unsigned i = SCAN_CELL(col, row);
    scan_key_t *k = &scan_keys[i];
    if (!valid) {
        return (k->flags & SCAN_KEY_DOWN) != 0u; /* invalid sample: nothing changes */
    }

    /* 1. Rest sampling, always first. */
    rest_learn(k, col, row, reading);

    /* 2. Factory rule. */
    uint16_t t = k->threshold;
    if (t != 0u) {
        bool down = (k->flags & SCAN_KEY_DOWN) != 0u;
        bool pressed = down ? reading > (uint16_t)(t - SCAN_HYSTERESIS) : reading > t;
        k->flags = pressed ? (SCAN_KEY_DOWN | SCAN_KEY_LATCHED) : 0u;
        k->extreme = 0u;
        return pressed;
    }

    /* 3. Fallback on the per-key range. */
    const scan_params_t *p = &scan_params;
    uint16_t base = g_settings.baseline[i];
    uint16_t v = 0u;
    if (reading > base) {
        uint32_t tr = ((uint32_t)(reading - base) * scan_scale[i]) >> 16;
        v = tr > 1000u ? 1000u : (uint16_t)tr; /* travel caps at 1100; 1000 is the bottom for decisions */
    }
    if (p->rapid_trigger) {
        return rapid_trigger(k, v, p);
    }
    if (!(k->flags & SCAN_KEY_DOWN)) {
        if (v >= p->press_point) {
            k->flags |= SCAN_KEY_DOWN;
        }
    } else if (v <= p->release_point) {
        k->flags &= (uint8_t)~SCAN_KEY_DOWN;
    }
    return (k->flags & SCAN_KEY_DOWN) != 0u;
}

/* ---- The pass ----------------------------------------------------------------------------------------- */

static inline bool set_bit(uint16_t *matrix, unsigned col, unsigned row, bool down)
{
    uint16_t old = matrix[row];
    uint16_t bit = (uint16_t)(1u << col);
    uint16_t nw = down ? (uint16_t)(old | bit) : (uint16_t)(old & ~bit);
    matrix[row] = nw;
    return nw != old;
}

SCAN_RAMFUNC bool scan_pass_cells(uint16_t *matrix, bool battery)
{
    gpio_regs_t *pb = GPIOB;
    gpio_regs_t *pc = GPIOC;
    adc_regs_t *adc = ADC1;
    const uint16_t discharge = battery ? SCAN_BAT_DISCHARGE_TICKS : SCAN_USB_DISCHARGE_TICKS;
    const uint16_t settle = battery ? SCAN_BAT_SETTLE_TICKS : SCAN_USB_SETTLE_TICKS;
    bool changed = false;
    bool have_pending = false, pend_valid = false;
    uint8_t pend_col = 0u, pend_row = 0u;
    uint16_t pend_val = 0u;
    uint16_t last_release = 0u;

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

            /* 6. ADC idle (ADSTP clear), bounded. */
            bool valid = true;
            uint32_t n = SCAN_CELL_POLLS;
            while (adc->CR & ADC_CR_ADSTP) {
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
    return changed;
}
