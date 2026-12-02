/*
 * Key processing (archived-docs/20261202/spec/keys.md). Section numbers below are keys.md's.
 *
 * SPDX-License-Identifier: MIT
 */
#include "keys.h"

#include <string.h>

#include "keymap.h"
#include "output.h"

#define LAYER_COUNT 16u

/* 3.1: last state of each row */
static uint16_t s_rows[MATRIX_ROW_COUNT];
/* 5.3: code resolved at press, per key index (0 = nothing remembered) */
static uint32_t s_press_code[KEY_COUNT];

/* 5.1 layer state */
static uint8_t s_held[LAYER_COUNT];
static uint16_t s_latched;
static int8_t s_default;
static uint16_t s_active;

/* 7.1 keyboard state */
static uint8_t s_real[8], s_weak[8];
static uint8_t s_slot[KB_SLOTS], s_slot_refs[KB_SLOTS];
static uint8_t s_bitmap[KB_BITMAP_BYTES];

/* 6.3 batch */
static bool s_dirty;              /* the state changed since the last produced change */
static uint8_t s_touched[24];     /* usages 0x00-0xBF added or removed in this batch */

/* ---- layers (5) ------------------------------------------------------------------------------------- */

static uint16_t held_set(void)
{
    uint16_t h = 0;
    for (unsigned i = 0; i < LAYER_COUNT; i++) {
        if (s_held[i]) {
            h |= (uint16_t)(1u << i);
        }
    }
    return h;
}

static void layers_update(void)
{
    uint16_t a = (uint16_t)(s_latched | held_set());
    if (s_default >= 0) {
        a |= (uint16_t)(1u << s_default);
    }
    s_active = a ? a : 1u;
}

uint16_t keys_layer_state(void) { return s_active; }
int keys_default_layer(void) { return s_default; }

void keys_layer_hold(unsigned layer, bool add)
{
    if (layer >= LAYER_COUNT) {
        return;
    }
    if (add) {
        if (s_held[layer] < 255u) {
            s_held[layer]++;
        }
    } else if (s_held[layer]) {
        s_held[layer]--;
    }
    layers_update();
}

/* 5.2 */
static uint32_t resolve(unsigned k)
{
    uint16_t overlay = (uint16_t)(s_latched | held_set());
    uint16_t set = overlay ? overlay : (s_default >= 0 ? (uint16_t)(1u << s_default) : 1u);
    for (int l = (int)LAYER_COUNT - 1; l >= 0; l--) {
        if (set & (1u << l)) {
            uint32_t c = keymap_get((unsigned)l, k);
            if (c != KC_TRANSPARENT) {
                return c;
            }
        }
    }
    if (s_default >= 0 && set != (uint16_t)(1u << s_default)) {
        return keymap_get((unsigned)s_default, k);
    }
    return KC_TRANSPARENT;
}

/* ---- keyboard state (7) ----------------------------------------------------------------------------- */

static uint8_t mods_of(const uint8_t refs[8])
{
    uint8_t m = 0;
    for (unsigned i = 0; i < 8u; i++) {
        if (refs[i]) {
            m |= (uint8_t)(1u << i);
        }
    }
    return m;
}

uint8_t keys_mods(void) { return (uint8_t)(mods_of(s_real) | mods_of(s_weak)); }

static void refs_change(uint8_t refs[8], uint8_t mask, bool add)
{
    for (unsigned i = 0; i < 8u; i++) {
        if (!(mask & (1u << i))) {
            continue;
        }
        if (add) {
            if (refs[i] < 255u) {
                refs[i]++;
            }
        } else if (refs[i]) {
            refs[i]--;
        }
    }
}

static bool bit_get(uint8_t u) { return (s_bitmap[u >> 3] >> (u & 7u)) & 1u; }
static void bit_put(uint8_t u, bool on)
{
    if (on) {
        s_bitmap[u >> 3] |= (uint8_t)(1u << (u & 7u));
    } else {
        s_bitmap[u >> 3] &= (uint8_t)~(1u << (u & 7u));
    }
}

/* 7.2; returns whether the state changed */
static bool usage_press(uint8_t u)
{
    bool bit_changed = !bit_get(u);
    bit_put(u, true);
    unsigned n = 0;
    for (; n < KB_SLOTS && s_slot[n]; n++) {
        if (s_slot[n] == u) {
            if (s_slot_refs[n] < 255u) {
                s_slot_refs[n]++;
            }
            return bit_changed;
        }
    }
    if (n == KB_SLOTS) { /* a 7th key evicts the oldest; it stays in the bitmap */
        memmove(&s_slot[0], &s_slot[1], KB_SLOTS - 1u);
        memmove(&s_slot_refs[0], &s_slot_refs[1], KB_SLOTS - 1u);
        n = KB_SLOTS - 1u;
    }
    s_slot[n] = u;
    s_slot_refs[n] = 1;
    return true;
}

/* 7.3 */
static bool usage_release(uint8_t u)
{
    for (unsigned i = 0; i < KB_SLOTS && s_slot[i]; i++) {
        if (s_slot[i] != u) {
            continue;
        }
        if (s_slot_refs[i] > 1u) {
            s_slot_refs[i]--;
            return false;
        }
        memmove(&s_slot[i], &s_slot[i + 1u], KB_SLOTS - 1u - i);
        memmove(&s_slot_refs[i], &s_slot_refs[i + 1u], KB_SLOTS - 1u - i);
        s_slot[KB_SLOTS - 1u] = 0;
        s_slot_refs[KB_SLOTS - 1u] = 0;
        bit_put(u, false);
        return true;
    }
    bool was = bit_get(u); /* evicted earlier */
    bit_put(u, false);
    return was;
}

/* A state change: the snapshot goes to the report pipeline (usb.md 8). */
static void produce(void)
{
    kb_report_t r;
    r.mods = keys_mods();
    memcpy(r.slots, s_slot, sizeof r.slots);
    memcpy(r.bitmap, s_bitmap, sizeof r.bitmap);
    s_dirty = false;
    (void)report_keyboard(&r);
}

/* 6.3: produce the accumulated change, if any, and start a new batch */
static void flush(void)
{
    if (s_dirty) {
        produce();
    }
    memset(s_touched, 0, sizeof s_touched);
}

static void announce(uint16_t usage, bool pressed, uint32_t now)
{
#if !defined(IKAROSU_VARIANT_RECOVERY)
    keys_hook_key_sent(usage, pressed, now);
#else
    (void)usage;
    (void)pressed;
    (void)now;
#endif
}

/* An ordinary key (0x01-0xBF) arriving in a batch: added without its own change (6.3). */
static void batch_usage(uint8_t u, bool pressed, uint32_t now)
{
    uint8_t bit = (uint8_t)(1u << (u & 7u));
    if (s_touched[u >> 3] & bit) { /* the same usage a second time in this batch: flush first */
        flush();
    }
    s_touched[u >> 3] |= bit;
    announce(u, pressed, now);
    if (pressed ? usage_press(u) : usage_release(u)) {
        s_dirty = true;
    }
}

void keys_send_usage(uint8_t usage, bool pressed, uint32_t now)
{
    flush();
    if (usage < 0x01u || usage > 0xBFu) {
        return;
    }
    announce(usage, pressed, now);
    if (pressed ? usage_press(usage) : usage_release(usage)) {
        produce();
    }
}

void keys_send_real_mods(uint8_t mask, bool add)
{
    flush();
    uint8_t before = keys_mods();
    refs_change(s_real, mask, add);
    if (keys_mods() != before) {
        produce();
    }
}

/* 7.3 last paragraph: a physical modifier (never batched) */
static void modifier_key(uint8_t u, bool pressed, uint32_t now)
{
    announce(u, pressed, now);
    uint8_t before = keys_mods();
    refs_change(s_real, (uint8_t)(1u << (u - HID_MOD_FIRST)), pressed);
    if (keys_mods() != before) {
        produce();
    }
}

/* 7.4: modified key 0100MMKK */
static void modified_key(uint32_t code, bool pressed)
{
    uint8_t mm = (uint8_t)(code >> 8), kk = (uint8_t)code;
    if (kk >= HID_MOD_FIRST && kk <= HID_MOD_LAST) {
        mm |= (uint8_t)(1u << (kk - HID_MOD_FIRST));
        kk = 0;
    } else if (kk < 0x01u || kk > 0xBFu) {
        kk = 0; /* deliberate difference: such a KK is ignored, the key acts as its modifiers alone */
    }
    uint8_t before = keys_mods();
#if !defined(IKAROSU_VARIANT_RECOVERY)
    /* main: the modifier goes out in a change of its own first (macOS reads an NKRO key bit before its
     * modifier bit); on release the key goes first */
    if (pressed) {
        refs_change(s_weak, mm, true);
        if (keys_mods() != before) {
            produce();
        }
        if (kk && usage_press(kk)) {
            produce();
        }
    } else {
        if (kk && usage_release(kk)) {
            produce();
        }
        before = keys_mods();
        refs_change(s_weak, mm, false);
        if (keys_mods() != before) {
            produce();
        }
    }
#else
    /* recovery: modifier and key in one change */
    bool changed;
    if (pressed) {
        refs_change(s_weak, mm, true);
        changed = kk && usage_press(kk);
    } else {
        changed = kk && usage_release(kk);
        refs_change(s_weak, mm, false);
    }
    if (changed || keys_mods() != before) {
        produce();
    }
#endif
}

/* ---- processing an edge (6) ------------------------------------------------------------------------- */

/* 6.1 step 4: key hooks, in order; true = claimed */
static bool key_hooks(uint32_t code, bool pressed, uint32_t now)
{
#if !defined(IKAROSU_VARIANT_RECOVERY)
    if (ansi_key_hook(code, pressed, now)) {
        return true;
    }
    if (pressed && code >= KC_BT_FIRST && code <= KC_OUTPUT_USB) {
        output_key_pressed((uint16_t)code); /* the request log (hybrid) */
    }
    if (code == KC_OUTPUT_USB) { /* 8, hybrid.md 4 (2026-12-01): output Bluetooth -> USB, on either power source */
        if (pressed && output_is_bluetooth()) {
            output_toggle();
        }
        return true;
    }
#else
    (void)now;
    if (code == KC_NO_KEY) { /* recovery Fn+Q: claimed, does nothing */
        return true;
    }
    if (pressed && code >= KC_BT_FIRST && code <= KC_BT_LAST) {
        output_key_pressed((uint16_t)code); /* the request log (hybrid) */
    }
#endif
    if (code >= KC_BT_FIRST && code <= KC_BT_LAST) { /* the Bluetooth hook (hybrid, keys/output.h) */
        if (pressed) {
            output_bluetooth_key((uint16_t)code);
        }
        return true;
    }
    return false;
}

/* 6.1 step 5: classes (first match wins); everything else does nothing (6.4) */
static void act(uint32_t code, bool pressed, uint32_t now)
{
    uint32_t arg = code & 0x00FFFFFFu;
    switch (KC_CLASS(code)) {
    case KC_CLASS_PLAIN:
        if (code >= 0x01u && code <= 0xBFu) {
            batch_usage((uint8_t)code, pressed, now);
        } else if (code >= HID_MOD_FIRST && code <= HID_MOD_LAST) {
            modifier_key((uint8_t)code, pressed, now);
        } else if (code == KC_RESET && pressed) {
            keys_hook_reset();
        }
        break;
    case KC_CLASS_MO:
        if (arg < LAYER_COUNT) {
            keys_layer_hold(arg, pressed);
        }
        break;
    case KC_CLASS_TG:
        if (arg < LAYER_COUNT && pressed) {
            s_latched ^= (uint16_t)(1u << arg);
            layers_update();
        }
        break;
    case KC_CLASS_TO:
        if (arg < LAYER_COUNT && pressed) {
            s_latched = (uint16_t)(1u << arg);
            layers_update();
        }
        break;
    case KC_CLASS_DF:
        if (arg < LAYER_COUNT && pressed) {
            if (s_default < 0) { /* the first default removes layer 0 as a base under everything */
                s_latched &= (uint16_t)~1u;
            }
            s_default = (int8_t)arg;
            layers_update();
        }
        break;
    case KC_CLASS_MODKEY:
        modified_key(code, pressed);
        break;
    case KC_CLASS_CONSUMER: { /* 7.5: there is no consumer state beyond the last usage sent */
        uint16_t u = (uint16_t)code;
        announce((uint16_t)(0x8000u | u), pressed, now);
        (void)report_consumer(pressed ? u : 0u);
        break;
    }
    default:
        break;
    }
}

static void edge(unsigned row, unsigned col, bool pressed, uint32_t now)
{
    int k = key_index(row, col);
    keys_hook_presence(k, pressed, now);
#if !defined(IKAROSU_VARIANT_RECOVERY)
    if (ansi_observe(k, pressed, now)) {
        return;
    }
#endif
    if (k < 0) {
        return;
    }
    uint32_t code;
    if (pressed) {
        code = resolve((unsigned)k);
        s_press_code[k] = code;
    } else {
        code = s_press_code[k];
        if (code == KC_TRANSPARENT) {
            code = resolve((unsigned)k);
        }
        s_press_code[k] = KC_TRANSPARENT;
    }
    if (code == KC_TRANSPARENT) {
        return;
    }
    if (code >= HID_MOD_FIRST) { /* anything but an ordinary key (or a macro number) flushes first */
        flush();
    }
    if (key_hooks(code, pressed, now)) {
        return;
    }
    act(code, pressed, now);
}

void keys_row(unsigned row, uint16_t cols, bool first, uint32_t now)
{
    if (row >= MATRIX_ROW_COUNT) {
        return;
    }
    cols &= 0x7FFFu;
    uint16_t changed = (uint16_t)(cols ^ s_rows[row]);
    s_rows[row] = cols;
    for (unsigned c = 0; c < MATRIX_COL_COUNT; c++) {
        if (!(changed & (1u << c))) {
            continue;
        }
        if (first) { /* the first edge of a new scan batch: flush the previous one */
            flush();
            first = false;
        }
        edge(row, c, (cols >> c) & 1u, now);
    }
}

void keys_round_end(void) { flush(); }

void keys_init(void)
{
    memset(s_rows, 0, sizeof s_rows);
    memset(s_press_code, 0, sizeof s_press_code);
    memset(s_held, 0, sizeof s_held);
    s_latched = 1u;
    s_default = -1;
    memset(s_real, 0, sizeof s_real);
    memset(s_weak, 0, sizeof s_weak);
    memset(s_slot, 0, sizeof s_slot);
    memset(s_slot_refs, 0, sizeof s_slot_refs);
    memset(s_bitmap, 0, sizeof s_bitmap);
    s_dirty = false;
    memset(s_touched, 0, sizeof s_touched);
    layers_update();
#if !defined(IKAROSU_VARIANT_RECOVERY)
    ansi_init();
#endif
}
