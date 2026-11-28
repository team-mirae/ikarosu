/*
 * ANSI compatibility mode (main build, IKAROSU_ANSI; docs/ansi-mode.md).
 *
 * For a host set to the US (ANSI) layout: every key types what its JIS keycap says. Fn+RShift
 * (IKAROSU_K_ANSI) turns on layer 3, which holds the unshifted JIS labels as US keycodes (Vial-editable,
 * e.g. @ = LSFT(2)). With LShift held, the keys whose JIS shifted label differs from the US one are
 * translated here, by physical position (fixed in firmware): e.g. Shift+2 types " and Shift+7 types '.
 * LShift stays a real Shift, so Shift+letters, Shift+arrows and Ctrl/Alt/Cmd+Shift work as usual.
 *
 * Esc, either Fn, 半角/全角, 英数/無変換, かな/変換, カタカナ and RShift return to normal (layer 0); the key
 * then does what it does on layer 0. Ctrl doesn't (Ctrl+key is used on Windows/Linux).
 * While the mode is on, the orange LED blinks (1 s on, 1 s off) and bada-tide is refused.
 */
#ifdef IKAROSU_ANSI
#include <stdbool.h>
#include <stdint.h>

#include "FreeRTOS.h"
#include "task.h"
#include "hooks.h"
#include "keys.h"
#include "layers.h"
#include "keyboard.h"

#include "keymap_generated.h"
#include "ikarosu_tide.h"

#define ANSI_LAYER 3
#define POS_LSHIFT 42 /* dmk flat index (config.h LAYOUT) */

/* With LShift held: what the key at this position sends. keep_shift 0 = Shift is lifted for the key
 * (the US key for that symbol is unshifted); kc 0 = nothing (JIS has no shifted label there). */
typedef struct { uint8_t pos, kc, keep_shift; } shifted_t;
static const shifted_t SHIFTED[] = {
    {2, HID_KEY_APOSTROPHE, 1},      /* 2  -> "  */
    {6, HID_KEY_7, 1},               /* 6  -> &  */
    {7, HID_KEY_APOSTROPHE, 0},      /* 7  -> '  */
    {8, HID_KEY_9, 1},               /* 8  -> (  */
    {9, HID_KEY_0, 1},               /* 9  -> )  */
    {10, 0, 0},                      /* 0  -> (none) */
    {11, HID_KEY_EQUAL, 0},          /* -  -> =  */
    {12, HID_KEY_GRAVE, 1},          /* ^  -> ~  */
    {13, HID_KEY_BACKSLASH, 1},      /* ¥  -> |  */
    {26, HID_KEY_GRAVE, 0},          /* @  -> `  */
    {27, HID_KEY_BRACKET_LEFT, 1},   /* [  -> {  */
    {39, HID_KEY_EQUAL, 1},          /* ;  -> +  */
    {40, HID_KEY_8, 1},              /* :  -> *  */
    {41, HID_KEY_BRACKET_RIGHT, 1},  /* ]  -> }  */
    {53, HID_KEY_MINUS, 1},          /* ろ -> _  */
};
#define N_SHIFTED (sizeof(SHIFTED) / sizeof(SHIFTED[0]))

static bool s_lshift;                   /* LShift physically held */
static uint8_t s_down[N_SHIFTED];       /* translated keys held: 1 = sent with Shift lifted, 2 = with Shift kept */

static bool ansi_active(void) { return (layers_get_state() & (1U << ANSI_LAYER)) != 0; }

bool ikarosu_ansi_on(void) { return ansi_active(); }
extern void ikarosu_tide_sync(void);
static void sync_tide(void) { ikarosu_tide_sync(); } /* refuses tide while the mode is on (pfu_usb.c) */

static void ansi_set(bool on) {
    if (on) layers_on(ANSI_LAYER);
    else layers_off(ANSI_LAYER);
    sync_tide();
}

static bool ansi_matrix_change(uint8_t row, uint8_t col, bool pressed) {
    int16_t pos = keyboard_get_flat_key_index(row, col);
    if (pos == POS_LSHIFT) s_lshift = pressed;
    for (unsigned i = 0; i < N_SHIFTED; i++) {
        if (SHIFTED[i].pos != pos) continue;
        const shifted_t *s = &SHIFTED[i];
        if (pressed) {
            if (!ansi_active() || !s_lshift) return false;
            if (s->kc) {
                if (!s->keep_shift) keyboard_send_modifiers(MOD_LSHIFT, false);
                keyboard_send_key(s->kc, true);
            }
            s_down[i] = s->keep_shift ? 2 : 1;
            return true;
        }
        if (!s_down[i]) return false; /* pressed outside the translation: dmk releases it */
        if (s->kc) {
            keyboard_send_key(s->kc, false);
            if (s_down[i] == 1 && s_lshift) keyboard_send_modifiers(MOD_LSHIFT, true);
        }
        s_down[i] = 0;
        return true;
    }
    sync_tide(); /* layer 3 may have been changed some other way (a TG/MO key set in Vial) */
    return false;
}

/* The key as resolved by the keymap: in layer 3 these positions are transparent, so it's layer 0's key. */
static bool is_exit_key(uint32_t key) {
    switch (key) {
    case HID_KEY_ESCAPE:
    case HID_KEY_GRAVE:            /* 半角/全角 */
    case HID_KEY_INTERNATIONAL_2:  /* カタカナ/ひらがな */
    case HID_KEY_INTERNATIONAL_4:  /* 変換 */
    case HID_KEY_INTERNATIONAL_5:  /* 無変換 */
    case HID_KEY_LANG_1:           /* かな */
    case HID_KEY_LANG_2:           /* 英数 */
    case HID_KEY_SHIFT_RIGHT:
        return true;
    default:
        return (key & 0xFF000000UL) == DMK_MO && (key & 0xFF) == 1; /* either Fn */
    }
}

static bool ansi_process_key(uint32_t key, bool pressed) {
    if (key == IKAROSU_K_ANSI) {
        if (pressed) ansi_set(true);
        return true;
    }
    if (pressed && ansi_active() && is_exit_key(key)) ansi_set(false); /* and the key goes on as usual */
    return false;
}

/* The orange LED blinks while the mode is on (called from ikarosu_led_override, ikarosu_presence.c). */
bool ikarosu_ansi_led_override(uint8_t index, uint32_t now_ms, bool *on) {
    if (index != 1 || !ansi_active()) return false;
    *on = ((now_ms / 1000U) & 1U) == 0;
    return true;
}

DMK_HOOK_SUBSCRIBER(ikarosu_ansi_hooks, .matrix_change = ansi_matrix_change, .process_key = ansi_process_key);
#endif
