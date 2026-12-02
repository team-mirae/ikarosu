/*
 * The EEPROM settings record at 0x08081500 (archived-docs/20261202/spec/eeprom.md "Settings record", calibration.md "Settings
 * record"): layout, CRC-16/CCITT-FALSE, the load rules with their defaults, and the pure pieces of the save
 * (writable check, building the 336-byte image). Shared by the scan, keys and hybrid modules.
 *
 * Who does what:
 * - platform_matrix_hw_init (scan module) calls settings_record_load() once, before the scheduler.
 * - Everyone else reads g_settings (or settings_get()). Treat it as read-only: the only run-time changes in
 *   ikarosu are the last Bluetooth profile and the output choice (settings_record_set_last_profile,
 *   settings_record_set_output_bt, hybrid module).
 * - Writing the record back (main variant only, 500 ms after the last change, word by word in the USB task)
 *   belongs to the hybrid/USB modules: settings_record_writable() + settings_record_build() give them the
 *   image; the EEPROM word writer is theirs (eeprom.md "Writing the data EEPROM"). Not implemented here.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef SETTINGS_RECORD_H
#define SETTINGS_RECORD_H

#include <stdbool.h>
#include <stdint.h>

#define SETTINGS_RECORD_ADDR    0x08081500u
#define SETTINGS_RECORD_SIZE    336u
#define SETTINGS_RECORD_MAGIC   0x484B4A45u /* bytes 45 4A 4B 48: JIS record */
#define SETTINGS_RECORD_VERSION 2u
#define SETTINGS_CELLS          75u         /* 15 columns x 5 rows, index col * 5 + row */
#define SETTINGS_RECORD_CRC_WORD 1u        /* word 1 holds the version, actuation % and the CRC (bytes 4-7) */

typedef struct {
    /* Fallback ranges, per cell (col * 5 + row), as loaded (or the defaults 800 / 3170). */
    uint16_t baseline[SETTINGS_CELLS];
    uint16_t peak[SETTINGS_CELLS];

    /* Fallback parameters (calibration.md "Fallback parameters"), permille unless noted. */
    uint16_t actuation;       /* 750 */
    uint16_t rt_press;        /* 25 */
    uint16_t rt_release;      /* 25 */
    uint16_t reset_zone;      /* 50 */
    uint16_t classic_release; /* 100 */
    uint8_t rt_byte;          /* byte 308 as stored: never used (no rapid trigger), written back unchanged */
    uint8_t bottom_dead_zone; /* steps of 25 permille, 5 */

    /* Scanning (ec-scan.md) */
    uint8_t scan_rate;        /* index 0-4, 4 = 1.25 ms */
    bool power_saving;        /* USB power saving (recovery variant only), default on */
    bool oversampling;        /* USB oversampling request, default off */
    bool bt_oversampling;     /* battery oversampling request, default off */
    bool custom_calibration;  /* default set */

    /* Keys (keys.md) */
    uint8_t tapping_term;     /* 10 ms units, 22 */
    uint8_t quick_tap_term;   /* 10 ms units, 15 */
    bool permissive_hold;     /* 1 */
    bool tap_preferred;       /* 0 */
    uint8_t grave_esc_ignore;    /* byte 318 bits 3-4 */
    uint8_t grave_esc_overrides; /* byte 331 high nibble */

    /* Indicators (indicators.md) */
    uint8_t led_mode[2];      /* 2, 3 */

    /* Debug bits: no effect in ikarosu, loaded and re-saved. */
    uint8_t debug_flags;      /* byte 332 bits 0-5 */
    bool ec_debug;            /* byte 321 bit 4, kept as loaded */

    /* Absent actuation curve: loaded per byte and re-saved, never applied. */
    uint8_t curve[6];         /* 00 0f 32 50 28 0a */

    /* Hybrid (hybrid.md) */
    uint8_t sleep_probe_hz;   /* 1-10, 1 */
    uint8_t sleep_minutes;    /* 30 (ignored by ikarosu, kept) */
    bool matrix_wake;         /* off */
    uint8_t indicator_flags;  /* 0x0F */
    uint8_t short_action;     /* 1 */
    uint8_t deep_index;       /* 2 (3 min) */
    uint8_t long_action;      /* 0 */
    uint8_t last_profile;     /* 0-3, 0 */
    bool output_bt;           /* byte 321 bit 5: the output choice, 1 = Bluetooth (hybrid.md 4), default USB */

    bool record_valid;        /* the stored record passed magic, version and CRC at load */
} settings_t;

/* The live settings. Loaded once at boot; read-only afterwards except through the setter below. */
extern settings_t g_settings;
static inline const settings_t *settings_get(void) { return &g_settings; }

/* CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, MSB first, no reflection, no final XOR). */
uint16_t settings_crc16(const uint8_t *p, uint32_t len);

/* Defaults into `s` (every field; record_valid = false). */
void settings_defaults(settings_t *s);

/* Decode a 336-byte record image into `s` with eeprom.md's load rules (all defaults unless magic, version
 * and CRC match; then each field only if in range). Returns s->record_valid. */
bool settings_parse(settings_t *s, const uint8_t *rec);

/* Load g_settings from the EEPROM record (boot, before the scheduler). */
bool settings_record_load(void);

/* Build the 336-byte record image the main variant writes, from `s` (eeprom.md "Save"): CRC included. */
void settings_record_build(const settings_t *s, uint8_t out[SETTINGS_RECORD_SIZE]);

/* eeprom.md "Save", writable check on the record currently stored: any record with the JIS magic (whatever its
 * version and other bytes, so a damaged record is rewritten whole), or an all-zero area. Never anything else. */
bool settings_record_writable(const uint8_t cur[SETTINGS_RECORD_SIZE]);

/* Hybrid module: the selected Bluetooth profile (0-3). Returns true when it differs from the stored value,
 * i.e. the record became dirty and a save is due (the 500 ms deferred writer is the caller's). Call from one
 * task; the writer snapshots g_settings in a critical section. */
bool settings_record_set_last_profile(uint8_t profile);

/* Hybrid module: the output choice (hybrid.md 4, byte 321 bit 5). Returns true when it changed (a save is due, as
 * for the last profile). Same calling rules as settings_record_set_last_profile. */
bool settings_record_set_output_bt(bool bt);

#endif /* SETTINGS_RECORD_H */
