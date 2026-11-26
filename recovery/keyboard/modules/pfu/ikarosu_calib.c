/*
 * Factory actuation points (docs/calibration.md), read-only.
 *
 * Stock A2.49 decides a key with: pressed when reading > T, released when reading <= T - 50, where T comes
 * from the factory tables in EEPROM. On dmk's ADC scale we use T = rest + F1[k]:
 *   rest  = this key's average reading over its first REST_SAMPLES scans after power-up,
 *   F1[k] = factory table at 0x08081100 (the factory actuation distance above rest).
 * A key falls back to dmk's own decision (threshold 0) if the factory tables aren't marked valid
 * (0xAAAA at 0x08081310), its factory value or rest level is out of range (e.g. held at power-up).
 * Nothing here writes flash or EEPROM.
 */
#include <stdint.h>

#include "config.h"

#define KEYS 128 /* index col*8+row, as stock's tables */
#define REST_SAMPLES 64
#define FACTORY_VALID ((const volatile uint16_t *)0x08081310UL)
#define FACTORY_F1 ((const volatile int16_t *)0x08081100UL)
#define REST_MAX 700        /* dmk's rest readings are 0-350 on the test keyboard */
#define F1_MIN 800
#define F1_MAX 2600

static uint16_t s_threshold[KEYS];
static uint32_t s_rest_sum[KEYS];
static uint16_t s_rest[KEYS];
static uint8_t s_rest_n[KEYS];

/* Called from the scan loop for every valid reading (patches/0002), before the key decision. */
void ikarosu_calib_sample(uint8_t col, uint8_t row, uint16_t val) {
    unsigned i = (unsigned)col * 8U + row;
    if (i >= KEYS || s_rest_n[i] >= REST_SAMPLES) return;
    s_rest_sum[i] += val;
    if (++s_rest_n[i] < REST_SAMPLES) return;
    uint16_t rest = (uint16_t)(s_rest_sum[i] / REST_SAMPLES);
    s_rest[i] = rest;
    int16_t f1 = FACTORY_F1[i];
    if (*FACTORY_VALID == 0xAAAA && rest <= REST_MAX && f1 >= F1_MIN && f1 <= F1_MAX)
        s_threshold[i] = (uint16_t)(rest + f1);
}

/* 0 = no factory threshold for this key (yet): dmk decides. */
uint16_t ikarosu_threshold(uint8_t col, uint8_t row) {
    unsigned i = (unsigned)col * 8U + row;
    return i < KEYS ? s_threshold[i] : 0;
}

/* For diagnostics: 0 = thresholds, 1 = measured rest levels. */
uint16_t ikarosu_calib_value(uint8_t kind, uint8_t i) {
    if (i >= KEYS) return 0;
    return kind == 0 ? s_threshold[i] : s_rest[i];
}
