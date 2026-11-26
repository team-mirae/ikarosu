/*
 * ikarosu diagnostics on the PFU vendor channel: read-only, for working out the factory calibration
 * (docs/calibration.md). Command 0xF0 is unused by stock (stock answers 55 55 99 01).
 *
 *   AA AA F0 01 03 <offset LE16> <n>   read n (<= 58) EEPROM bytes at 0x08080000 + offset (< 0x1800)
 *   AA AA F0 02 03 <kind> <start> <n>  n (<= 29) per-key readings, u16 LE, index col*8+row from <start>;
 *                                      kind 0 = last, 1 = minimum, 2 = maximum since boot or reset,
 *                                      3 = factory threshold in use (0 = dmk decides), 4 = rest at power-up
 *   AA AA F0 03 00                     reset minimum/maximum
 * Reply: 55 55 F0 <status> <sub> <len> <data>; status 1 = bad request. Nothing here writes flash or EEPROM.
 */
#include <stdint.h>
#include <string.h>

#include "config.h"

#define DIAG_KEYS 128 /* protocol index col*8+row, as stock's tables */
#define SLOTS (MATRIX_COLS * MATRIX_ROWS) /* RAM: col*MATRIX_ROWS+row */
static inline int slot(unsigned idx) {
    unsigned col = idx >> 3, row = idx & 7;
    return (col < MATRIX_COLS && row < MATRIX_ROWS) ? (int)(col * MATRIX_ROWS + row) : -1;
}
#define EEPROM_BASE 0x08080000UL
#define EEPROM_SIZE 0x1800U

static volatile uint16_t s_last[SLOTS], s_min[SLOTS], s_max[SLOTS];
static volatile uint8_t s_reset = 1;

void ikarosu_diag_sample(uint8_t col, uint8_t row, uint16_t val) {
    if (col >= MATRIX_COLS || row >= MATRIX_ROWS) return;
    unsigned i = (unsigned)col * MATRIX_ROWS + row;
    if (s_reset) { /* lazily clear, from the scan task only */
        for (unsigned k = 0; k < SLOTS; k++) {
            s_min[k] = 0xFFFF;
            s_max[k] = 0;
        }
        s_reset = 0;
    }
    s_last[i] = val;
    if (val < s_min[i]) s_min[i] = val;
    if (val > s_max[i]) s_max[i] = val;
}

/* Fills one 64-byte reply. Returns 1 if the request was a diagnostics command. */
int ikarosu_diag_handle(const uint8_t *req, uint8_t *reply) {
    if (req[0] != 0xAA || req[1] != 0xAA || req[2] != 0xF0) return 0;
    uint8_t sub = req[3], len = req[4];
    memset(reply, 0, 64);
    reply[0] = 0x55;
    reply[1] = 0x55;
    reply[2] = 0xF0;
    reply[4] = sub;
    uint8_t *out = reply + 6;
    uint8_t n = 0;
    int ok = 0;
    if (sub == 0x01 && len == 3) {
        uint16_t off = (uint16_t)(req[5] | (req[6] << 8));
        n = req[7];
        if (n <= 58 && (uint32_t)off + n <= EEPROM_SIZE) {
            memcpy(out, (const void *)(EEPROM_BASE + off), n);
            ok = 1;
        }
    } else if (sub == 0x02 && len == 3) {
        uint8_t kind = req[5], start = req[6], cnt = req[7];
        extern uint16_t ikarosu_calib_value(uint8_t kind, uint8_t i);
        const volatile uint16_t *src = kind == 0 ? s_last : kind == 1 ? s_min : kind == 2 ? s_max : 0;
        if ((src || kind == 3 || kind == 4) && cnt <= 29 && (unsigned)start + cnt <= DIAG_KEYS) {
            for (uint8_t k = 0; k < cnt; k++) {
                int s = slot(start + k);
                uint16_t v = src ? (s < 0 ? 0 : src[s]) : ikarosu_calib_value((uint8_t)(kind - 3), (uint8_t)(start + k));
                out[2 * k] = (uint8_t)v;
                out[2 * k + 1] = (uint8_t)(v >> 8);
            }
            n = (uint8_t)(cnt * 2);
            ok = 1;
        }
    } else if (sub == 0x03 && len == 0) {
        s_reset = 1;
        ok = 1;
    }
    reply[3] = ok ? 0 : 1;
    reply[5] = ok ? n : 0;
    return 1;
}
