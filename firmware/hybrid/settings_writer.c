/*
 * Settings-record writer (eeprom.md "Save"). See settings_writer.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include "settings_writer.h"

/* At least 1 ms between two written words: the tick must have advanced twice (1 ms ticks). */
#define WORD_GAP_TICKS 2u

/* The order the words are written in: word 0 (magic), then the body, and the CRC word last, so the stored record
 * fails its CRC check only between the first and the last written word. A save is still not atomic. */
static unsigned write_order(unsigned k)
{
    if (k == 0u) {
        return 0u;
    }
    return k == SETTINGS_RECORD_WORDS - 1u ? SETTINGS_RECORD_CRC_WORD : k + 1u;
}

void settings_writer_mark(settings_writer_t *w, uint32_t now)
{
    w->dirty = true;
    w->dirty_at = now;
}

static void fail(settings_writer_t *w, uint32_t now)
{
    w->active = false;
    w->failures++;
    settings_writer_mark(w, now); /* retry 500 ms later */
}

static bool start(settings_writer_t *w, const settings_writer_io_t *io)
{
    for (unsigned i = 0; i < SETTINGS_RECORD_WORDS; i++) {
        uint32_t v = io->read_word(SETTINGS_RECORD_ADDR + 4u * i);
        w->image[4u * i + 0u] = (uint8_t)v;
        w->image[4u * i + 1u] = (uint8_t)(v >> 8);
        w->image[4u * i + 2u] = (uint8_t)(v >> 16);
        w->image[4u * i + 3u] = (uint8_t)(v >> 24);
    }
    if (!settings_record_writable(w->image)) {
        w->dropped++; /* ANSI record or foreign data: never written (a JIS record, even damaged, is) */
        return false;
    }
    /* Built straight from the live settings, no snapshot: after boot only two single bytes change (last_profile,
     * output_bt, settings_record.c), so no field is read half-written, and the CRC is computed from the image
     * just built. A change during the build marks the record changed again, and the next save writes it. */
    settings_record_build(&g_settings, w->image);
    w->active = true;
    w->word = 0u;
    return true;
}

bool settings_writer_service(settings_writer_t *w, const settings_writer_io_t *io, uint32_t now)
{
    if (!w->active) {
        if (!w->dirty || (uint32_t)(now - w->dirty_at) < SETTINGS_SAVE_DELAY_MS) {
            return w->dirty;
        }
        w->dirty = false;
        if (!start(w, io)) {
            return false;
        }
    }
    while (w->word < SETTINGS_RECORD_WORDS) {
        unsigned idx = write_order(w->word);
        uint32_t addr = SETTINGS_RECORD_ADDR + 4u * idx;
        const uint8_t *p = &w->image[4u * idx];
        uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
        if (io->read_word(addr) == v) {
            w->word++; /* equal: skipped, no delay */
            continue;
        }
        if (w->wrote && (uint32_t)(now - w->last_write) < WORD_GAP_TICKS) {
            return true; /* the 1 ms gap after the last written word */
        }
        if (!io->write_word(addr, v)) {
            fail(w, now);
            return true;
        }
        w->wrote = true;
        w->last_write = now;
        w->word++;
        return true; /* one written word per pass */
    }
    w->active = false;
    w->saves++;
    return w->dirty;
}
