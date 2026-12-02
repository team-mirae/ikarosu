/*
 * Factory actuation points (archived-docs/20261202/calibration.md), read-only.
 *
 * Stock A2.49 decides a key with: pressed when reading > T, released when reading <= T - 50, where T comes
 * from the factory tables in EEPROM. On dmk's ADC scale we use T = rest + F1[k]:
 *   rest  = this key's average reading over its first REST_SAMPLES (16) scans after power-up,
 *   F1[k] = factory table at 0x08081100 (the factory actuation distance above rest).
 * A key falls back to dmk's own decision (threshold 0) if the factory tables aren't marked valid
 * (0xAAAA at 0x08081310), its factory value or rest level is out of range (e.g. held at power-up).
 * Diagnostics read the rest level back as threshold - F1[k] (0 for keys without a factory threshold).
 * Nothing here writes flash or EEPROM.
 */
#include <stdint.h>

#include "config.h"

#define KEYS (MATRIX_COLS * MATRIX_ROWS) /* RAM arrays: index col*MATRIX_ROWS+row (75 keys) */
#define FACTORY_INDEX(col, row) ((unsigned)(col) * 8U + (row)) /* stock's tables: col*8+row */
#define REST_SAMPLES 16 /* 16 x 4095 fits the 16-bit sum */
#define FACTORY_VALID ((const volatile uint16_t *)0x08081310UL)
#define FACTORY_F1 ((const volatile int16_t *)0x08081100UL)
#define REST_MAX 700        /* dmk's rest readings are 0-350 on the test keyboard */
#define F1_MIN 800
#define F1_MAX 2600

static uint16_t s_threshold[KEYS];
static uint16_t s_rest_sum[KEYS];
static uint8_t s_rest_n[KEYS];

/* Called from the scan loop for every valid reading (patches/0002), before the key decision. */
void ikarosu_calib_sample(uint8_t col, uint8_t row, uint16_t val) {
    if (col >= MATRIX_COLS || row >= MATRIX_ROWS) return;
    unsigned i = (unsigned)col * MATRIX_ROWS + row;
    if (s_rest_n[i] >= REST_SAMPLES) return;
    s_rest_sum[i] += val;
    if (++s_rest_n[i] < REST_SAMPLES) return;
    uint16_t rest = (uint16_t)(s_rest_sum[i] / REST_SAMPLES);
    int16_t f1 = FACTORY_F1[FACTORY_INDEX(col, row)];
    if (*FACTORY_VALID == 0xAAAA && rest <= REST_MAX && f1 >= F1_MIN && f1 <= F1_MAX)
        s_threshold[i] = (uint16_t)(rest + f1);
}

/* 0 = no factory threshold for this key (yet): dmk decides. */
uint16_t ikarosu_threshold(uint8_t col, uint8_t row) {
    if (col >= MATRIX_COLS || row >= MATRIX_ROWS) return 0;
    return s_threshold[(unsigned)col * MATRIX_ROWS + row];
}

/* For diagnostics, by stock index col*8+row: 0 = thresholds, 1 = measured rest levels. */
uint16_t ikarosu_calib_value(uint8_t kind, uint8_t idx) {
    uint8_t col = idx >> 3, row = idx & 7;
    if (col >= MATRIX_COLS || row >= MATRIX_ROWS) return 0;
    unsigned i = (unsigned)col * MATRIX_ROWS + row;
    /* The rest level isn't kept (RAM): it is the threshold minus the factory distance, for keys that have one. */
    uint16_t t = s_threshold[i];
    return kind == 0 ? t : (t ? (uint16_t)(t - FACTORY_F1[FACTORY_INDEX(col, row)]) : 0);
}
