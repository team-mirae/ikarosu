/*
 * ANSI compatibility mode (main build; keys.md 9, docs/ansi-mode.md). Ported from our
 * recovery/keyboard/modules/pfu/ikarosu_ansi.c onto this tree's key engine, with keys.md's deliberate
 * difference: entering while the mode is already on does nothing.
 *
 * For a host set to the US (ANSI) layout: layer 3 holds the unshifted JIS labels as US keycodes; with LShift held,
 * the keys whose JIS shifted label differs from the US one are translated here by physical position.
 *
 * SPDX-License-Identifier: MIT
 */
#include "keys.h"

#if !defined(IKAROSU_VARIANT_RECOVERY)

#define ANSI_LAYER 3u
#define KEY_LSHIFT 42

/* With LShift held: what the key at this index sends. keep_shift 0 = Shift is lifted for the key (the US key for
 * that symbol is unshifted); usage 0 = nothing (JIS has no shifted label there). */
typedef struct {
    uint8_t k, usage, keep_shift;
} shifted_t;
static const shifted_t SHIFTED[] = {
    {2, 0x34, 1},  /* 2  -> "  */
    {6, 0x24, 1},  /* 6  -> &  */
    {7, 0x34, 0},  /* 7  -> '  */
    {8, 0x26, 1},  /* 8  -> (  */
    {9, 0x27, 1},  /* 9  -> )  */
    {10, 0, 0},    /* 0  -> (none) */
    {11, 0x2E, 0}, /* -  -> =  */
    {12, 0x35, 1}, /* ^  -> ~  */
    {13, 0x31, 1}, /* ¥  -> |  */
    {26, 0x35, 0}, /* @  -> `  */
    {27, 0x2F, 1}, /* [  -> {  */
    {39, 0x2E, 1}, /* ;  -> +  */
    {40, 0x25, 1}, /* :  -> *  */
    {41, 0x30, 1}, /* ]  -> }  */
    {53, 0x2D, 1}, /* ろ -> _  */
};
#define N_SHIFTED (sizeof SHIFTED / sizeof SHIFTED[0])

static bool s_lshift;            /* LShift (key index 42) physically held */
static uint8_t s_down[N_SHIFTED]; /* translated keys held: 1 = sent with Shift lifted, 2 = with Shift kept */

void ansi_init(void)
{
    s_lshift = false;
    for (unsigned i = 0; i < N_SHIFTED; i++) {
        s_down[i] = 0;
    }
}

bool ansi_on(void) { return (keys_layer_state() & (1u << ANSI_LAYER)) != 0; }

static void ansi_set(bool on)
{
    keys_layer_hold(ANSI_LAYER, on);
    keys_hook_tide_sync();
}

bool ansi_observe(int k, bool pressed, uint32_t now)
{
    if (k == KEY_LSHIFT) {
        s_lshift = pressed;
    }
    for (unsigned i = 0; i < N_SHIFTED; i++) {
        if ((int)SHIFTED[i].k != k) {
            continue;
        }
        const shifted_t *s = &SHIFTED[i];
        if (pressed) {
            if (!ansi_on() || !s_lshift) {
                return false;
            }
            if (s->usage) {
                if (!s->keep_shift) {
                    keys_send_real_mods(MOD_BIT_LSHIFT, false);
                }
                keys_send_usage(s->usage, true, now);
            }
            s_down[i] = s->keep_shift ? 2u : 1u;
            return true;
        }
        if (!s_down[i]) {
            return false; /* pressed outside the translation: released normally */
        }
        if (s->usage) {
            keys_send_usage(s->usage, false, now);
            if (s_down[i] == 1u && s_lshift) {
                keys_send_real_mods(MOD_BIT_LSHIFT, true);
            }
        }
        s_down[i] = 0;
        return true;
    }
    keys_hook_tide_sync(); /* layer 3 may have changed some other way (a TG/MO key set in Vial) */
    return false;
}

/* The key as resolved by the keymap (layer 3 is transparent there, so it's layer 0's key). */
static bool is_exit_key(uint32_t code)
{
    switch (code) {
    case HID_KEY_ESCAPE:
    case HID_KEY_GRAVE:
    case HID_KEY_INT2:
    case HID_KEY_INT4:
    case HID_KEY_INT5:
    case HID_KEY_LANG1:
    case HID_KEY_LANG2:
    case HID_MOD_RSHIFT:
    case KC_MO(1):
        return true;
    default:
        return false;
    }
}

bool ansi_key_hook(uint32_t code, bool pressed, uint32_t now)
{
    (void)now;
    if (code == KC_ANSI_MODE) {
        if (pressed && !ansi_on()) {
            ansi_set(true);
        }
        return true;
    }
    if (pressed && ansi_on() && is_exit_key(code)) {
        ansi_set(false); /* and the key goes on as usual */
    }
    return false;
}

#endif
