/*
 * ikarosu recovery image: PFU HHKB Keymap Tool protocol. See pfu_proto.h.
 * Reply layouts follow openhhkb's clean-room core (CC0) and real-keyboard captures; command
 * coverage and error replies follow the stock A2.49 application.
 */
#include "pfu_proto.h"

#include <string.h>

static uint8_t *reply(uint8_t *replies, int i, uint8_t cmd, uint8_t status, uint8_t chunk, uint8_t len) {
    uint8_t *r = replies + i * PFU_REPORT_LEN;
    memset(r, 0, PFU_REPORT_LEN);
    r[0] = 0x55;
    r[1] = 0x55;
    r[2] = cmd;
    r[3] = status;
    r[4] = chunk;
    r[5] = len;
    return r + 6;
}

/* HID keyboard usage for a banner character: a-z, keypad 0-9 and keypad '.' (the keymap tool labels them
 * without a shifted symbol); anything else, '_' included, is blank (0x00, drawn as an empty key). */
static uint8_t usage_of(char c) {
    if (c >= 'a' && c <= 'z') return (uint8_t)(0x04 + (c - 'a'));
    if (c >= '1' && c <= '9') return (uint8_t)(0x59 + (c - '1'));
    if (c == '0') return 0x62;
    if (c == '.') return 0x63;
    return 0x00;
}

/* Writes `s` from PFU position `first` downwards (positions fall left to right along a row). */
static void put_row(uint8_t km[128], int first, const char *s) {
    for (int i = 0; s[i]; i++) km[first - i] = usage_of(s[i]);
}

/* What GetKeymap reports for every profile and layer: a notice, not a keymap (keymaps are edited with ikarosu's
 * remap tool or Vial).
 *   number row from 1:   ikarosu's version up to the first '-' (at most 13 keys), e.g. "1.0.0"
 *   Q row from Q:        "ikarosu"
 *   A row from A:        ".teammirae"
 *   , . / ろ:            ".com"
 * PFU positions (69 = Esc ... 1 = Right): 1 = 68, Q = 53, A = 39, ろ = 16. Digits and '.' are keypad keys; the
 * '_' and every other key are 0x00 (blank). */
void pfu_banner(const char *version, uint8_t km[128]) {
    char ver[14] = {0};
    for (int i = 0; version && version[i] && version[i] != '-' && i < 13; i++) ver[i] = version[i];
    memset(km, 0, 128);
    put_row(km, 68, ver);
    put_row(km, 53, "ikarosu");
    put_row(km, 39, ".teammirae");
    put_row(km, 19, ".com"); /* , . / ろ = 19 18 17 16 */
}

static void put_str(uint8_t *dst, const char *s, size_t n) {
    size_t i = 0;
    for (; s && i < n && s[i]; i++) dst[i] = (uint8_t)s[i];
}

int pfu_handle_report(const pfu_identity_t *id, uint8_t dipsw, const uint8_t *req, size_t req_len,
                      uint8_t *replies, pfu_action_t *action) {
    *action = PFU_ACTION_NONE;
    if (req_len < 5 || req[0] != 0xAA || req[1] != 0xAA) return 0;
    const uint8_t cmd = req[2], chunk = req[3], len = req[4];

    switch (cmd) {
    case 0x01: /* NotifyApplicationState */
        reply(replies, 0, cmd, 0, 0, 0);
        return 1;
    case 0x04: /* ConfirmKeymap */
    case 0x07: /* keyboard mode / DIP reset */
    case 0x08: /* SetSleepSetting */
    case 0x86: /* SetKeymap: ikarosu takes no settings over this channel, only firmware updates (E0) */
        reply(replies, 0, cmd, 1, 0, 0);
        return 1;

    case 0x02: { /* GetKeyboardInformation */
        uint8_t *r = replies;
        reply(replies, 0, cmd, 0, 0, 0x39);
        put_str(r + 6, id->type_number, 20);
        put_str(r + 26, id->revision, 4);
        put_str(r + 30, id->serial, 16);
        memcpy(r + 46, id->app_version, 4);
        memcpy(r + 54, id->boot_version, 4);
        r[62] = 0x00; /* running firmware state: application */
        return 1;
    }
    case 0x05: { /* GetDipswInformation: 12 bytes, one per switch, 1 = ON */
        /* SW1/SW2 always read as Mac mode (SW1 ON, SW2 OFF), whatever the switches say, to match the constant
         * 0x06 reply: PFU's tool refuses a keyboard whose mode differs from the one its DIP switches select. */
        dipsw = (uint8_t)((dipsw & ~0x03U) | 0x01U);
        uint8_t *p = reply(replies, 0, cmd, 0, 0, 12);
        for (int i = 0; i < 6; i++) p[i] = (dipsw >> i) & 1U;
        return 1;
    }
    case 0x06: /* GetKeyboardMode */
        reply(replies, 0, cmd, 0, 0, 1)[0] = id->keyboard_mode;
        return 1;
    case 0x09: /* GetSleepSetting */
        reply(replies, 0, cmd, 0, 0, 1)[0] = id->sleep_setting;
        return 1;

    case 0x87: { /* GetKeymap: AA AA 87 00 02 <mode> <fn> -> 3 chunks of 58 + 58 + 12 bytes; the banner for all */
        uint8_t km[128];
        pfu_banner(id->version, km);
        static const struct { uint8_t marker, off, len; } parts[3] = {{0x41, 0, 58}, {0x82, 58, 58}, {0xC3, 116, 12}};
        for (int i = 0; i < 3; i++)
            memcpy(reply(replies, i, cmd, 0, parts[i].marker, parts[i].len), km + parts[i].off, parts[i].len);
        return 3;
    }

    case 0xE0: /* FirmupModeChange: only the bare request is accepted, as on stock, and only after the user
                * confirmed it on the keyboard (presence chord: A S D F held for 2 s, docs/presence.md) */
        if (chunk == 0 && len == 0 && !pfu_e0_allowed()) {
            reply(replies, 0, cmd, PFU_STATUS_PRESENCE, 0, 0);
        } else if (chunk == 0 && len == 0) {
            reply(replies, 0, cmd, 0, 0, 0);
            *action = PFU_ACTION_ENTER_UPDATER;
        } else {
            reply(replies, 0, cmd, 1, 0, 0);
        }
        return 1;

    case 0xD0: /* factory/maintenance commands: refused by the recovery image */
    case 0xE1: case 0xE2: case 0xE3: /* update data: the stock app refuses these too; Bank 1 takes them */
    case 0xE4: case 0xE5: case 0xE6: case 0xE7:
        reply(replies, 0, cmd, 1, 0, 0);
        return 1;
    default: /* unknown command: stock answers 55 55 99 01 */
        reply(replies, 0, 0x99, 1, 0, 0);
        return 1;
    }
}
