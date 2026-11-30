/*
 * Keycode translation (vial.md 5.1, 5.2, 5.3).
 *
 * SPDX-License-Identifier: MIT
 */
#include "vial_translate.h"

/* 5.3: consumer usages of VIA 0x00A8 + i */
static const uint16_t CONSUMER[23] = {
    0x0E2, 0x0E9, 0x0EA, 0x0B5, 0x0B6, 0x0B7, 0x0CD, 0x183, 0x0B8, 0x18A, 0x192, 0x194,
    0x221, 0x223, 0x224, 0x225, 0x226, 0x227, 0x22A, 0x0B3, 0x0B4, 0x06F, 0x070,
};

/* u': Vial's mouse-key numbers moved into the stored mouse range */
static uint32_t mouse_in(uint32_t b)
{
    if (b >= 0xCDu && b <= 0xD5u) {
        return b - 0xCDu + 0xF0u;
    }
    if (b >= 0xD9u && b <= 0xDFu) {
        return b - 0xD9u + 0xF9u;
    }
    return b;
}

static uint32_t mouse_out(uint32_t b)
{
    if (b >= 0xF0u && b <= 0xF8u) {
        return b - 0xF0u + 0xCDu;
    }
    if (b >= 0xF9u && b <= 0xFFu) {
        return b - 0xF9u + 0xD9u;
    }
    return b;
}

/* 5-bit VIA modifier field -> 8-bit mask (bit 4 = right-hand) */
static uint32_t mask_of(uint32_t m)
{
    return (m & 0x10u) ? (m & 0x0Fu) << 4 : (m & 0x0Fu);
}

/* 8-bit mask -> 5-bit VIA field; -1 if it mixes left and right */
static int vmods_of(uint32_t mask)
{
    if ((mask & 0x0Fu) && (mask & 0xF0u)) {
        return -1;
    }
    return (mask & 0xF0u) ? (int)(0x10u + (mask >> 4)) : (int)mask;
}

uint32_t via_to_stored(uint16_t via)
{
    uint32_t v = via;
    if (v == 0x0000u) {
        return 0x40000000u; /* KC_NO: no key (deliberate difference: the reference stored 0) */
    }
    if (v == 0x0001u) {
        return 0; /* KC_TRNS */
    }
    if (v <= 0x00A4u) {
        return v;
    }
    if (v <= 0x00A7u) {
        return 0; /* system power/sleep/wake: unsupported (deliberate difference) */
    }
    if (v <= 0x00BEu) {
        return 0x20000000u | CONSUMER[v - 0xA8u];
    }
    if (v <= 0x00FFu) {
        return mouse_in(v);
    }
    if (v <= 0x1FFFu) { /* modified key */
        return 0x01000000u + (mask_of((v >> 8) & 0x1Fu) << 8) + mouse_in(v & 0xFFu);
    }
    if (v <= 0x3FFFu) { /* mod-tap */
        return 0x88000000u + (mask_of((v >> 8) & 0x1Fu) << 8) + mouse_in(v & 0xFFu);
    }
    if (v <= 0x4FFFu) { /* layer-tap */
        return 0x84000000u + (((v >> 8) & 0x0Fu) << 8) + mouse_in(v & 0xFFu);
    }
    if (v >= 0x5200u && v <= 0x520Fu) {
        return 0x0C000000u + (v & 0x0Fu); /* TO */
    }
    if (v >= 0x5220u && v <= 0x523Fu) {
        return 0x10000000u + (v & 0x0Fu); /* MO */
    }
    if (v >= 0x5240u && v <= 0x524Fu) {
        return 0x0D000000u + (v & 0x0Fu); /* DF */
    }
    if (v >= 0x5260u && v <= 0x527Fu) {
        return 0x08000000u + (v & 0x0Fu); /* TG */
    }
    if (v >= 0x5280u && v <= 0x529Fu) {
        return 0x02020000u + (v & 0x0Fu); /* one-shot layer */
    }
    if (v >= 0x52A0u && v <= 0x52BFu) {
        return 0x02010000u + (mask_of(v & 0x1Fu) << 8); /* one-shot modifier */
    }
    if (v == 0x5C00u || v == 0x7C00u) {
        return 0x00007C00u; /* QK_BOOT (old and new) */
    }
    if ((v >= 0x7100u && v <= 0x71FFu) || (v >= 0x7820u && v <= 0x782Bu) || (v >= 0x7A00u && v <= 0x7AFFu) ||
        (v >= 0x7E00u && v <= 0x7F3Fu)) {
        return v; /* MIDI, RGB, passthrough, custom */
    }
    if (v >= 0x7700u && v <= 0x771Fu) {
        return 0xC0u + (v - 0x7700u); /* macros M0-M31 */
    }
    return 0; /* everything unsupported: transparent */
}

uint16_t stored_to_via(uint32_t s)
{
    uint32_t cls = s >> 24;
    if (cls == 0x02u) { /* 1: one-shot */
        if (s & 0x00010000u) {
            int vm = vmods_of((s >> 8) & 0xFFu);
            return vm < 0 ? 0 : (uint16_t)(0x52A0u + (unsigned)vm);
        }
        return (uint16_t)(0x5280u + (s & 0x0Fu));
    }
    if (s == 0u) { /* 2 */
        return 0x0001u;
    }
    if (s == 0x40000000u) {
        return 0x0000u;
    }
    if (cls == 0x20u) { /* 3: consumer */
        for (unsigned i = 0; i < sizeof CONSUMER / sizeof CONSUMER[0]; i++) {
            if (CONSUMER[i] == (s & 0xFFFFu)) {
                return (uint16_t)(0x00A8u + i);
            }
        }
        return 0x0000u;
    }
    if ((s >= 0x7820u && s <= 0x782Bu) || s == 0x7C00u) { /* 4 */
        return (uint16_t)s;
    }
    if (s >= 0xC0u && s <= 0xDFu) { /* 5: macros */
        return (uint16_t)(0x7700u + (s - 0xC0u));
    }
    if (cls == 0x10u) { /* 6: MO */
        return (uint16_t)(0x5220u + (s & 0xFFu));
    }
    if (cls == 0x08u) { /* TG */
        return (uint16_t)(0x5260u + (s & 0xFFu));
    }
    if (cls == 0x0Cu || cls == 0x0Du) { /* 7: TO / DF */
        uint32_t layer = s & 0x00FFFFFFu;
        if (layer >= 16u) {
            return 0x0000u;
        }
        return (uint16_t)((cls == 0x0Cu ? 0x5200u : 0x5240u) + layer);
    }
    if ((s >> 28) == 0x8u) { /* 8: hold-tap; kind in bits 24-27 */
        uint32_t tap = mouse_out(s & 0xFFu), kind = (s >> 24) & 0x0Fu, hold = (s >> 8) & 0xFFu;
        if ((s >> 16) & 0xFFu) {
            return 0x0000u; /* tap must be a plain key */
        }
        if (kind == 0x4u && hold < 16u) {
            return (uint16_t)(0x4000u + (hold << 8) + tap);
        }
        if (kind == 0x8u) {
            int vm = vmods_of(hold);
            return vm < 0 ? 0 : (uint16_t)(0x2000u + ((unsigned)vm << 8) + tap);
        }
        return 0x0000u;
    }
    if (cls == 0x01u) { /* 9: modified key */
        int vm = vmods_of((s >> 8) & 0xFFu);
        return vm < 0 ? 0 : (uint16_t)(((unsigned)vm << 8) + mouse_out(s & 0xFFu));
    }
    if ((s >= 0x7100u && s <= 0x71FFu) || (s >= 0x7A00u && s <= 0x7AFFu) || (s >= 0x7E00u && s <= 0x7F3Fu)) {
        return (uint16_t)s; /* 10 */
    }
    if (s >= 0xF0u && s <= 0xFFu) { /* 11 */
        return (uint16_t)mouse_out(s);
    }
    return s <= 0xFFu ? (uint16_t)s : 0x0000u; /* 12 */
}
