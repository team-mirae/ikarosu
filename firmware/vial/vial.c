/*
 * VIA protocol 9 / Vial protocol 6 commands (vial.md 3-5, 7, 8). Main build only.
 *
 * SPDX-License-Identifier: MIT
 */
#include "vial.h"

#include <string.h>

#include "keymap.h"
#include "keymap_store.h"
#include "vial_definition.h"
#include "vial_translate.h"

#define MATRIX_ENTRIES (MATRIX_ROW_COUNT * MATRIX_COL_COUNT) /* 75 per layer (buffer addressing) */

/* VIA keycode of a (layer, row, col); 0x0001 for non-keys and layers >= 4 */
static uint16_t via_at(unsigned layer, unsigned row, unsigned col)
{
    int k = key_index(row, col);
    if (layer >= KEYMAP_LAYERS || k < 0) {
        return 0x0001u;
    }
    return stored_to_via(keymap_get(layer, (unsigned)k));
}

/* Store a VIA keycode at (layer, row, col); true if the entry changed. Out of range: nothing. */
static bool set_at(unsigned layer, unsigned row, unsigned col, uint16_t via)
{
    int k = key_index(row, col);
    if (layer >= KEYMAP_LAYERS || k < 0) {
        return false;
    }
    uint32_t s = via_to_stored(via);
    if (keymap_get(layer, (unsigned)k) == s) {
        return false;
    }
    keymap_set(layer, (unsigned)k, s);
    return true;
}

static void put32be(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

/* 0xFE: Vial commands (vial.md 4.1); the gate already answered 0x05-0x08 */
static bool changed_any;

static void vial_cmd(const uint8_t *req, uint8_t *resp)
{
    switch (req[1]) {
    case 0x00: /* keyboard id */
        resp[0] = 0x06;
        resp[1] = resp[2] = resp[3] = 0;
        memcpy(&resp[4], VIAL_KEYBOARD_ID, 8);
        break;
    case 0x01: /* definition size, little-endian */
        resp[0] = (uint8_t)VIAL_DEFINITION_SIZE;
        resp[1] = (uint8_t)(VIAL_DEFINITION_SIZE >> 8);
        resp[2] = resp[3] = 0;
        break;
    case 0x02: { /* definition page */
        uint32_t page = (uint32_t)req[2] + 256u * req[3];
        memset(resp, 0xFF, VIAL_REPORT_LEN);
        for (uint32_t i = 0; i < VIAL_REPORT_LEN; i++) {
            uint32_t at = page * VIAL_REPORT_LEN + i;
            if (at < VIAL_DEFINITION_SIZE) {
                resp[i] = VIAL_DEFINITION[at];
            }
        }
        break;
    }
    case 0x03: /* get encoder */
        resp[0] = 0x00;
        resp[1] = 0x01;
        resp[2] = 0x00;
        resp[3] = 0x01;
        break;
    case 0x04: /* set encoder: nothing; echo */
        break;
    case 0x0D: { /* dynamic entries: 8 combos only */
        uint8_t op = req[2], idx = req[3];
        if (op == 0) {
            memset(resp, 0, VIAL_REPORT_LEN);
            resp[1] = KEYMAP_COMBOS;
        } else if (op == 3) {
            memset(resp, 0, VIAL_REPORT_LEN);
            if (idx < KEYMAP_COMBOS) {
                memcpy(&resp[1], &keymap_ram.combos[idx * KEYMAP_COMBO_BYTES], KEYMAP_COMBO_BYTES);
            } else {
                resp[0] = 1;
            }
        } else if (op == 4) {
            if (idx < KEYMAP_COMBOS) {
                uint8_t *e = &keymap_ram.combos[idx * KEYMAP_COMBO_BYTES];
                if (memcmp(e, &req[4], KEYMAP_COMBO_BYTES)) {
                    memcpy(e, &req[4], KEYMAP_COMBO_BYTES);
                    changed_any = true;
                }
                memset(resp, 0, VIAL_REPORT_LEN);
            } else {
                memset(resp, 0, VIAL_REPORT_LEN);
                resp[0] = 1;
            }
        } else {
            memset(resp, 0xFF, VIAL_REPORT_LEN);
        }
        break;
    }
    default: /* 0x09-0x0C QMK settings, and anything else */
        memset(resp, 0xFF, VIAL_REPORT_LEN);
        break;
    }
}

bool vial_handle(const uint8_t *req, uint8_t *resp, uint32_t now)
{
    if (vial_gate(req, resp, now)) {
        return true;
    }
    memcpy(resp, req, VIAL_REPORT_LEN); /* bytes a command doesn't set echo the request */
    changed_any = false;
    switch (req[0]) {
    case 0x01: /* protocol version 9 */
        resp[1] = 0x00;
        resp[2] = 0x09;
        break;
    case 0x02: /* get keyboard value (sub 0x03 was refused by the gate) */
        if (req[1] == 0x01) {
            put32be(&resp[2], now);
        } else if (req[1] == 0x02) {
            put32be(&resp[2], 1u); /* layout option: JIS */
        } else if (req[1] == 0x04) {
            put32be(&resp[2], 4u);
        } else {
            resp[0] = 0xFF; /* deliberate difference: unknown subcommands answer "unhandled" */
        }
        break;
    case 0x03: /* set keyboard value */
        if (req[1] == 0x02) {
            put32be(&resp[2], 1u); /* nothing stored */
        } else {
            resp[0] = 0xFF;
        }
        break;
    case 0x04: { /* get keycode */
        uint16_t v = via_at(req[1], req[2], req[3]);
        resp[4] = (uint8_t)(v >> 8);
        resp[5] = (uint8_t)v;
        break;
    }
    case 0x05: /* set keycode */
        changed_any = set_at(req[1], req[2], req[3], (uint16_t)(req[4] << 8 | req[5]));
        break;
    case 0x0A: /* EEPROM reset: defaults, combos and macros zeroed; saved as a new generation if it changed */
        changed_any = keymap_reset_defaults();
        break;
    case 0x0B: /* bootloader jump: an immediate reset, no reply */
        vial_hook_reset();
        return false;
    case 0x0C: /* macro count */
        resp[1] = 16;
        break;
    case 0x0D: /* macro buffer size */
        resp[1] = 0x00;
        resp[2] = KEYMAP_MACRO_BYTES;
        break;
    case 0x0E: { /* macro get buffer */
        unsigned off = (unsigned)(req[1] << 8 | req[2]), size = req[3] > 28u ? 28u : req[3];
        if (off + size <= KEYMAP_MACRO_BYTES) {
            memcpy(&resp[4], &keymap_ram.macros[off], size);
        }
        break;
    }
    case 0x0F: { /* macro set buffer */
        unsigned off = (unsigned)(req[1] << 8 | req[2]), size = req[3] > 28u ? 28u : req[3];
        if (off + size <= KEYMAP_MACRO_BYTES && memcmp(&keymap_ram.macros[off], &req[4], size)) {
            memcpy(&keymap_ram.macros[off], &req[4], size);
            changed_any = true;
        }
        break;
    }
    case 0x10: /* macro reset */
        for (unsigned i = 0; i < KEYMAP_MACRO_BYTES; i++) {
            if (keymap_ram.macros[i]) {
                changed_any = true;
                keymap_ram.macros[i] = 0;
            }
        }
        break;
    case 0x11: /* layer count */
        resp[1] = KEYMAP_LAYERS;
        break;
    case 0x12:   /* get buffer */
    case 0x13: { /* set buffer */
        unsigned start = (unsigned)(req[1] << 8 | req[2]) / 2u;
        unsigned count = (req[3] > 28u ? 28u : req[3]) / 2u;
        for (unsigned i = 0; i < count; i++) {
            unsigned n = start + i, layer = n / MATRIX_ENTRIES, pos = n % MATRIX_ENTRIES;
            unsigned row = pos / MATRIX_COL_COUNT, col = pos % MATRIX_COL_COUNT;
            if (req[0] == 0x12) {
                uint16_t v = via_at(layer, row, col);
                resp[4 + 2 * i] = (uint8_t)(v >> 8);
                resp[5 + 2 * i] = (uint8_t)v;
            } else if (set_at(layer, row, col, (uint16_t)(req[4 + 2 * i] << 8 | req[5 + 2 * i]))) {
                changed_any = true;
            }
        }
        break;
    }
    case 0x14: /* get encoder: none */
        resp[4] = 0x00;
        resp[5] = 0x01;
        break;
    case 0x15: /* set encoder: nothing */
        break;
    case 0xFE:
        vial_cmd(req, resp);
        break;
    default: /* 0x06 (not implemented), 0x07-0x09 (no custom values), unknown */
        resp[0] = 0xFF;
        break;
    }
    if (changed_any) {
        keymap_store_changed(now); /* a save only when the RAM image changed */
    }
    return true;
}
