/*
 * Pure logic of the EC scan, compiled for the target (flash) and the host tests: fallback ranges, the
 * per-pass settings snapshot, scan rate and timer math, oversampling choice, publishing.
 * docs/spec/ec-scan.md, calibration.md.
 *
 * SPDX-License-Identifier: MIT
 */
#include "scan_internal.h"

#include "settings_record.h"

/* Scan-rate index -> compare period in µs (ec-scan.md "Scan period and timer", test vector 1). */
const uint16_t scan_period_us[SCAN_RATE_COUNT] = {10000u, 8000u, 4000u, 2000u, 1000u, 5000u, 11000u};

uint32_t scan_scale_for(uint16_t baseline, uint16_t peak)
{
    uint32_t range = peak > baseline ? (uint32_t)(peak - baseline) : 0u;
    if (range < 150u) {
        range = 1000u;
    }
    return 65536000u / range;
}

uint16_t scan_travel(uint16_t reading, uint16_t baseline, uint32_t scale)
{
    if (reading <= baseline) {
        return 0u;
    }
    uint32_t t = ((uint32_t)(reading - baseline) * scale) >> 16;
    return t > 1100u ? 1100u : (uint16_t)t;
}

void scan_calib_init(void)
{
    for (unsigned i = 0; i < SCAN_CELLS; i++) {
        scan_scale[i] = scan_scale_for(g_settings.baseline[i], g_settings.peak[i]);
        scan_keys[i] = (scan_key_t){0};
    }
    scan_params_snapshot(&scan_params);
}

static uint16_t min16(uint16_t a, uint16_t b) { return a < b ? a : b; }
static uint16_t max16(uint16_t a, uint16_t b) { return a > b ? a : b; }

void scan_params_snapshot(scan_params_t *p)
{
    const settings_t *s = &g_settings;
    bool rt = s->rapid_trigger != 0u;
    uint16_t press = s->rt_press;
    uint16_t release = rt ? s->rt_release : s->classic_release;
    if (rt && !s->custom_calibration) {
        press = max16(press, 100u);
        release = max16(release, 100u);
    }
    uint16_t a = min16(s->actuation, 1000u);
    press = min16(press, 1000u);
    release = min16(release, 1000u);
    uint16_t z = s->reset_zone;
    unsigned dz = 25u * s->bottom_dead_zone;

    p->rapid_trigger = rt ? 1u : 0u;
    p->actuation = a;
    p->rt_press = press;
    p->rt_release = release;
    p->reset_zone = z;
    p->dead_edge = dz > 1000u ? 0u : (uint16_t)(1000u - dz);
    p->press_point = a;
    p->release_point = a > release ? max16(z, (uint16_t)(a - release)) : z;
}

unsigned scan_effective_rate(bool battery, unsigned stored_rate)
{
    if (battery) {
        return SCAN_RATE_INDEX_BATTERY;
    }
    return stored_rate <= 4u ? stored_rate : SCAN_RATE_INDEX_DEFAULT;
}

unsigned scan_rate_divider(unsigned index) { return index == 0u ? 2u : 1u; }

uint16_t scan_period_ticks(unsigned index)
{
    return (uint16_t)(scan_period_us[index < SCAN_RATE_COUNT ? index : SCAN_RATE_INDEX_DEFAULT] * SCAN_TICKS_PER_US);
}

uint16_t scan_next_compare(uint16_t compare, uint16_t counter, uint16_t period)
{
    uint16_t next = (uint16_t)(compare + period);
    if ((uint16_t)(next - counter) > period) {
        next = (uint16_t)(counter + period); /* late interrupt: re-base on the counter */
    }
    return next;
}

uint32_t scan_timer_psc(uint32_t core_hz)
{
    uint32_t div = core_hz / SCAN_TIMER_HZ;
    return div ? div - 1u : 0u;
}

bool scan_oversampling_wanted(bool battery, unsigned effective_index, bool usb_request, bool bat_request)
{
    bool requested = battery ? bat_request : usb_request;
    return requested && effective_index != SCAN_RATE_INDEX_DEFAULT;
}

unsigned scan_publish_rows(const uint16_t live[SCAN_ROWS], uint16_t published[SCAN_ROWS], scan_send_fn send,
                           void *ctx)
{
    unsigned sent = 0u;
    for (unsigned r = 0; r < SCAN_ROWS; r++) {
        if (live[r] == published[r]) {
            continue;
        }
        uint16_t cols = live[r];
        if (!send(r, cols, sent == 0u, ctx)) {
            break; /* queue full: the rest go out after the next pass, with their newest state */
        }
        published[r] = cols;
        sent++;
    }
    return sent;
}

bool scan_adc_strike(uint8_t *count, bool timed_out)
{
    if (!timed_out) {
        *count = 0u;
        return false;
    }
    if (*count < 255u) {
        (*count)++;
    }
    return *count >= SCAN_ADC_STRIKES;
}
