/*
 * Settings record: CRC, load rules, defaults, image builder (archived-docs/20261202/spec/eeprom.md, calibration.md).
 * Pure logic plus one EEPROM read; compiled for the target and for the host tests.
 *
 * SPDX-License-Identifier: MIT
 */
#include "settings_record.h"

#include "stm32l072_regs.h"

settings_t g_settings;

/* Record offsets */
#define OFF_MAGIC     0u
#define OFF_VERSION   4u
#define OFF_ACT_PCT   5u
#define OFF_CRC       6u
#define OFF_BODY      8u
#define OFF_BASELINE  8u
#define OFF_PEAK      158u
#define OFF_RT        308u
#define OFF_BDZ       309u
#define OFF_ACT       310u
#define OFF_PRESS     312u
#define OFF_RELEASE   314u
#define OFF_RESET     316u
#define OFF_RATE      318u
#define OFF_TAPPING   319u
#define OFF_QUICKTAP  320u
#define OFF_FLAGS     321u
#define OFF_CLASSIC   322u
#define OFF_CURVE     324u
#define OFF_LED0      330u
#define OFF_LED1      331u
#define OFF_DEBUG     332u
#define OFF_BT0       333u
#define OFF_BT1       334u
#define OFF_BT2       335u

#define DEFAULT_BASELINE 800u
#define DEFAULT_PEAK     3170u /* 800 + 2370 (calibration.md "Ranges at boot") */

static const uint8_t curve_default[6] = {0x00, 0x0F, 0x32, 0x50, 0x28, 0x0A};
static const uint8_t curve_min[6] = {0, 2, 4, 6, 31, 0};
static const uint8_t curve_max[6] = {1, 94, 96, 98, 45, 10};

static uint16_t rd16(const uint8_t *p, unsigned off) { return (uint16_t)(p[off] | (p[off + 1u] << 8)); }
static uint32_t rd32(const uint8_t *p, unsigned off) { return rd16(p, off) | ((uint32_t)rd16(p, off + 2u) << 16); }
static void wr16(uint8_t *p, unsigned off, uint16_t v)
{
    p[off] = (uint8_t)v;
    p[off + 1u] = (uint8_t)(v >> 8);
}

uint16_t settings_crc16(const uint8_t *p, uint32_t len)
{
    uint16_t crc = 0xFFFFu;
    while (len--) {
        crc ^= (uint16_t)(*p++ << 8);
        for (unsigned b = 0; b < 8u; b++) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

void settings_defaults(settings_t *s)
{
    for (unsigned i = 0; i < SETTINGS_CELLS; i++) {
        s->baseline[i] = DEFAULT_BASELINE;
        s->peak[i] = DEFAULT_PEAK;
    }
    s->actuation = 750u;
    s->rt_press = 25u;
    s->rt_release = 25u;
    s->reset_zone = 50u;
    s->classic_release = 100u;
    s->rt_byte = 0u;
    s->bottom_dead_zone = 5u;
    s->scan_rate = 4u;
    s->power_saving = true;
    s->oversampling = false;
    s->bt_oversampling = false;
    s->custom_calibration = true;
    s->tapping_term = 22u;
    s->quick_tap_term = 15u;
    s->permissive_hold = true;
    s->tap_preferred = false;
    s->grave_esc_ignore = 0u;
    s->grave_esc_overrides = 0u;
    s->led_mode[0] = 2u;
    s->led_mode[1] = 3u;
    s->debug_flags = 0u;
    s->ec_debug = false;
    for (unsigned i = 0; i < 6u; i++) {
        s->curve[i] = curve_default[i];
    }
    s->sleep_probe_hz = 1u;
    s->sleep_minutes = 30u;
    s->matrix_wake = false;
    s->indicator_flags = 0x0Fu;
    s->short_action = 1u;
    s->deep_index = 2u;
    s->long_action = 0u;
    s->last_profile = 0u;
    s->output_bt = false;
    s->record_valid = false;
}

static bool in_range(unsigned v, unsigned lo, unsigned hi) { return v >= lo && v <= hi; }

bool settings_parse(settings_t *s, const uint8_t *rec)
{
    settings_defaults(s);
    if (rd32(rec, OFF_MAGIC) != SETTINGS_RECORD_MAGIC || rec[OFF_VERSION] != SETTINGS_RECORD_VERSION ||
        rd16(rec, OFF_CRC) != settings_crc16(rec + OFF_BODY, SETTINGS_RECORD_SIZE - OFF_BODY)) {
        return false;
    }
    s->record_valid = true;

    uint8_t rate = rec[OFF_RATE];
    if ((rate & 7u) <= 4u) {
        s->scan_rate = rate & 7u;
    }
    s->grave_esc_ignore = (rate >> 3) & 3u;
    s->power_saving = (rate & 0x80u) != 0u;

    if (in_range(rec[OFF_TAPPING], 5u, 50u)) {
        s->tapping_term = rec[OFF_TAPPING];
    }
    if (rec[OFF_QUICKTAP] <= 50u) {
        s->quick_tap_term = rec[OFF_QUICKTAP];
    }

    uint8_t f = rec[OFF_FLAGS];
    s->permissive_hold = (f & 0x01u) != 0u;
    s->tap_preferred = (f & 0x02u) != 0u;
    s->oversampling = (f & 0x04u) != 0u;
    s->custom_calibration = (f & 0x08u) != 0u;
    s->ec_debug = (f & 0x10u) != 0u;
    s->output_bt = (f & 0x20u) != 0u; /* hybrid.md 4; the reference writes 0 (USB) */

    if ((rec[OFF_LED0] & 0x0Fu) <= 4u) {
        s->led_mode[0] = rec[OFF_LED0] & 0x0Fu;
    }
    if ((rec[OFF_LED1] & 0x0Fu) <= 4u) {
        s->led_mode[1] = rec[OFF_LED1] & 0x0Fu;
    }
    if (in_range(rec[OFF_LED0] >> 4, 1u, 10u)) {
        s->sleep_probe_hz = rec[OFF_LED0] >> 4;
    }
    s->grave_esc_overrides = rec[OFF_LED1] >> 4;
    s->debug_flags = rec[OFF_DEBUG] & 0x3Fu;

    uint16_t v = rd16(rec, OFF_ACT);
    if (in_range(v, 25u, 1125u)) {
        s->actuation = v;
    }
    v = rd16(rec, OFF_PRESS);
    if (in_range(v, 25u, 1125u)) {
        s->rt_press = v;
    }
    v = rd16(rec, OFF_RELEASE);
    if (in_range(v, 25u, 1125u)) {
        s->rt_release = v;
    }
    v = rd16(rec, OFF_RESET);
    if (v <= 150u) {
        s->reset_zone = v;
    }
    if (s->actuation <= s->reset_zone) {
        s->actuation = (uint16_t)(s->reset_zone + 25u);
    }
    s->rt_byte = rec[OFF_RT]; /* kept as stored, never used (calibration.md "No rapid trigger") */
    if ((rec[OFF_DEBUG] & 0x40u) && rec[OFF_BDZ] <= 10u) {
        s->bottom_dead_zone = rec[OFF_BDZ];
    }
    v = rd16(rec, OFF_CLASSIC);
    if (in_range(v, 25u, 1125u)) {
        s->classic_release = v;
    }
    for (unsigned i = 0; i < 6u; i++) {
        uint8_t c = rec[OFF_CURVE + i];
        if (in_range(c, curve_min[i], curve_max[i])) {
            s->curve[i] = c;
        }
    }

    if (s->custom_calibration) {
        for (unsigned i = 0; i < SETTINGS_CELLS; i++) {
            uint16_t b = rd16(rec, OFF_BASELINE + 2u * i);
            uint16_t p = rd16(rec, OFF_PEAK + 2u * i);
            if (in_range(b, 20u, 2000u)) {
                s->baseline[i] = b;
            }
            if (p > s->baseline[i] + 150u && p <= 4095u) {
                s->peak[i] = p;
            }
        }
    }

    uint8_t bt0 = rec[OFF_BT0], bt1 = rec[OFF_BT1], bt2 = rec[OFF_BT2];
    s->bt_oversampling = (bt0 & 0xC0u) == 0xC0u;
    if (in_range(bt0 & 0x3Fu, 1u, 61u)) {
        s->sleep_minutes = (uint8_t)((bt0 & 0x3Fu) - 1u);
        s->matrix_wake = (bt1 & 0x01u) != 0u;
        if (bt2 & 0x80u) {
            s->indicator_flags = (bt1 >> 1) & 0x0Fu;
            s->short_action = bt1 >> 5;
            s->last_profile = (bt2 >> 5) & 3u;
            unsigned deep, lng;
            if (rec[OFF_DEBUG] & 0x80u) {
                unsigned packed = bt2 & 0x1Fu;
                deep = packed / 3u;
                lng = packed % 3u;
            } else {
                deep = 2u;
                lng = (bt2 >> 3) & 3u;
            }
            if (deep < 10u && lng < 3u) {
                s->deep_index = (uint8_t)deep;
                s->long_action = (uint8_t)lng;
            }
        }
    }
    return true;
}

bool settings_record_load(void)
{
    /* The data EEPROM is memory-mapped and byte-readable. */
    return settings_parse(&g_settings, PERIPH(const uint8_t, SETTINGS_RECORD_ADDR));
}

void settings_record_build(const settings_t *s, uint8_t out[SETTINGS_RECORD_SIZE])
{
    for (unsigned i = 0; i < SETTINGS_RECORD_SIZE; i++) {
        out[i] = 0u;
    }
    wr16(out, OFF_MAGIC, (uint16_t)SETTINGS_RECORD_MAGIC);
    wr16(out, OFF_MAGIC + 2u, (uint16_t)(SETTINGS_RECORD_MAGIC >> 16));
    out[OFF_VERSION] = SETTINGS_RECORD_VERSION;
    out[OFF_ACT_PCT] = (uint8_t)(s->actuation / 10u);
    for (unsigned i = 0; i < SETTINGS_CELLS; i++) {
        wr16(out, OFF_BASELINE + 2u * i, s->baseline[i]);
        wr16(out, OFF_PEAK + 2u * i, s->peak[i]);
    }
    out[OFF_RT] = s->rt_byte; /* unchanged */
    out[OFF_BDZ] = s->bottom_dead_zone;
    wr16(out, OFF_ACT, s->actuation);
    wr16(out, OFF_PRESS, s->rt_press);
    wr16(out, OFF_RELEASE, s->rt_release);
    wr16(out, OFF_RESET, s->reset_zone);
    out[OFF_RATE] = (uint8_t)((s->scan_rate & 7u) | ((s->grave_esc_ignore & 3u) << 3) |
                              (s->power_saving ? 0x80u : 0u));
    out[OFF_TAPPING] = s->tapping_term;
    out[OFF_QUICKTAP] = s->quick_tap_term;
    out[OFF_FLAGS] = (uint8_t)((s->permissive_hold ? 0x01u : 0u) | (s->tap_preferred ? 0x02u : 0u) |
                               (s->oversampling ? 0x04u : 0u) | (s->custom_calibration ? 0x08u : 0u) |
                               (s->ec_debug ? 0x10u : 0u) | (s->output_bt ? 0x20u : 0u) |
                               ((s->led_mode[0] & 3u) << 6));
    wr16(out, OFF_CLASSIC, s->classic_release);
    for (unsigned i = 0; i < 6u; i++) {
        out[OFF_CURVE + i] = s->curve[i];
    }
    out[OFF_LED0] = (uint8_t)((s->led_mode[0] & 0x0Fu) | (s->sleep_probe_hz << 4));
    out[OFF_LED1] = (uint8_t)((s->led_mode[1] & 0x0Fu) | (s->grave_esc_overrides << 4));
    out[OFF_DEBUG] = (uint8_t)((s->debug_flags & 0x3Fu) | 0x40u | 0x80u);
    out[OFF_BT0] = (uint8_t)(0x80u | (s->bt_oversampling ? 0x40u : 0u) | ((s->sleep_minutes + 1u) & 0x3Fu));
    out[OFF_BT1] = (uint8_t)((s->matrix_wake ? 1u : 0u) | ((s->indicator_flags & 0x0Fu) << 1) |
                             ((s->short_action & 7u) << 5));
    out[OFF_BT2] = (uint8_t)(0x80u | ((s->deep_index * 3u + s->long_action) & 0x1Fu) |
                             ((s->last_profile & 3u) << 5));
    wr16(out, OFF_CRC, settings_crc16(out + OFF_BODY, SETTINGS_RECORD_SIZE - OFF_BODY));
}

bool settings_record_writable(const uint8_t cur[SETTINGS_RECORD_SIZE])
{
    /* eeprom.md "Save": JIS magic -> always writable, whatever the version and the other bytes (a record damaged
     * by a failed write or a power loss is rewritten whole); magic 0 -> only an all-zero area; anything else
     * (ANSI records, foreign data) -> never. */
    uint32_t magic = rd32(cur, OFF_MAGIC);
    if (magic == SETTINGS_RECORD_MAGIC) {
        return true;
    }
    if (magic != 0u) {
        return false;
    }
    for (unsigned i = 4u; i < SETTINGS_RECORD_SIZE; i++) {
        if (cur[i] != 0u) {
            return false;
        }
    }
    return true;
}

bool settings_record_set_last_profile(uint8_t profile)
{
    profile &= 3u;
    if (g_settings.last_profile == profile) {
        return false;
    }
    g_settings.last_profile = profile;
    return true;
}

bool settings_record_set_output_bt(bool bt)
{
    if (g_settings.output_bt == bt) {
        return false;
    }
    g_settings.output_bt = bt;
    return true;
}
