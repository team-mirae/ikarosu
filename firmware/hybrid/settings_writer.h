/*
 * The settings-record writer (archived-docs/20261202/spec/eeprom.md "Save", main variant only): 500 ms after the last change, check
 * that the stored record may be overwritten, build the image from a snapshot of the live settings, and write its
 * 84 words (word 0, words 2-83, then word 1 with the CRC last), skipping equal words, at least 1 ms apart, from
 * the USB task (one written word per pass; the task waits 1 ms between passes while a save is being written).
 * Any failure relocks (the word writer does) and marks the record changed again (retry 500 ms later).
 *
 * Pure: EEPROM access and the snapshot come through settings_writer_io_t, so the host tests can inject failures.
 * In ikarosu the only change is the last Bluetooth profile (hybrid.md 11).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef SETTINGS_WRITER_H
#define SETTINGS_WRITER_H

#include <stdbool.h>
#include <stdint.h>

#include "settings_record.h"

#define SETTINGS_SAVE_DELAY_MS 500u
#define SETTINGS_RECORD_WORDS  (SETTINGS_RECORD_SIZE / 4u)

typedef struct {
    uint32_t (*read_word)(uint32_t addr);
    bool (*write_word)(uint32_t addr, uint32_t value); /* the common writer: skips equal words itself */
    void (*snapshot)(settings_t *out);                 /* copy of the live settings, in one critical section */
} settings_writer_io_t;

typedef struct {
    bool dirty;
    uint32_t dirty_at;
    bool active;
    uint8_t word;          /* next word index while active */
    bool wrote;            /* a word was written at last_write */
    uint32_t last_write;
    uint32_t saves;        /* completed saves (diagnostics, tests) */
    uint32_t failures;     /* failed attempts */
    uint32_t dropped;      /* saves refused by the writable check */
    uint8_t image[SETTINGS_RECORD_SIZE];
} settings_writer_t;

/* A setting changed (restarts the 500 ms timer). Any task; the caller provides the critical section. */
void settings_writer_mark(settings_writer_t *w, uint32_t now);

/* One USB-task pass: starts a due save, writes at most one differing word. Returns true while a save is in
 * progress or pending. */
bool settings_writer_service(settings_writer_t *w, const settings_writer_io_t *io, uint32_t now);

#endif /* SETTINGS_WRITER_H */
