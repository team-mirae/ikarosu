/*
 * Keymap slots (eeprom.md "Keymap slots"; main build only).
 *
 * Slot: word 0 magic "DMJ2", 1 generation, 2 checksum, 3 commit marker, 4-279 keymap (4 x 69), 280-299 combos,
 * 300-315 macros. Two slots; a save writes the slot that is not active, uncommitted first and committed last, so
 * power loss at any point leaves the previous keymap loadable.
 *
 * SPDX-License-Identifier: MIT
 */
#include "keymap_store.h"

#if !defined(IKAROSU_VARIANT_RECOVERY)

#include <string.h>

#include "eeprom_word.h"
#include "keymap.h"

#define PAYLOAD_WORDS 312u
#define STEP_COMMIT   316u

_Static_assert(sizeof(keymap_image_t) == PAYLOAD_WORDS * 4u, "RAM image = slot words 4-315");

static int8_t s_active = -1;     /* slot loaded or last committed */
static uint32_t s_generation;    /* current generation */
static bool s_timer;             /* a change is waiting for 500 ms of quiet */
static uint32_t s_changed_at;
static bool s_pending;           /* a save is due */
static bool s_running;
static uint8_t s_target;
static uint16_t s_step;
static uint32_t s_sum;           /* checksum of the RAM image when the save started */

static uint32_t slot_addr(unsigned s) { return s ? KM_SLOT1_ADDR : KM_SLOT0_ADDR; }
static uint32_t slot_word(unsigned s, unsigned w) { return eeprom_word_read(slot_addr(s) + 4u * w); }

static uint32_t fnv_word(uint32_t h, uint32_t w)
{
    for (unsigned i = 0; i < 4u; i++) {
        h = (h ^ ((w >> (8u * i)) & 0xFFu)) * 16777619u;
    }
    return h;
}

uint32_t keymap_store_checksum(uint32_t generation, const void *payload)
{
    uint32_t h = fnv_word(2166136261u, generation);
    for (unsigned i = 0; i < PAYLOAD_WORDS; i++) {
        uint32_t w;
        memcpy(&w, (const uint8_t *)payload + 4u * i, 4u);
        h = fnv_word(h, w);
    }
    return h;
}

/* Checksum of a slot as stored. */
static uint32_t slot_sum(unsigned s)
{
    uint32_t h = fnv_word(2166136261u, slot_word(s, 1));
    for (unsigned i = 0; i < PAYLOAD_WORDS; i++) {
        h = fnv_word(h, slot_word(s, 4u + i));
    }
    return h;
}

static bool slot_valid(unsigned s)
{
    return slot_word(s, 0) == KM_MAGIC && slot_word(s, 3) == KM_COMMIT && slot_word(s, 2) == slot_sum(s);
}

static bool slot_writable(unsigned s)
{
    uint32_t w0 = slot_word(s, 0);
    if (w0 == KM_MAGIC || (s == 0u && w0 == KM_MAGIC_FMT1) || slot_valid(s ^ 1u)) {
        return true;
    }
    for (unsigned i = 0; i < KM_SLOT_WORDS; i++) {
        if (slot_word(s, i)) {
            return false;
        }
    }
    return true;
}

static uint32_t ram_word(unsigned i)
{
    uint32_t w;
    memcpy(&w, (const uint8_t *)&keymap_ram + 4u * i, 4u);
    return w;
}

void keymap_store_load(void)
{
    keymap_load_defaults();
    s_active = -1;
    s_generation = 0;
    s_timer = s_pending = s_running = false;
    bool v0 = slot_valid(0), v1 = slot_valid(1);
    int use = -1;
    if (v0 && v1) {
        use = (int32_t)(slot_word(1, 1) - slot_word(0, 1)) > 0 ? 1 : 0;
    } else if (v0) {
        use = 0;
    } else if (v1) {
        use = 1;
    }
    if (use < 0) {
        return; /* defaults; nothing written until the first change */
    }
    uint8_t *dst = (uint8_t *)&keymap_ram;
    for (unsigned i = 0; i < PAYLOAD_WORDS; i++) {
        uint32_t w = slot_word((unsigned)use, 4u + i);
        memcpy(dst + 4u * i, &w, 4u);
    }
    s_active = (int8_t)use;
    s_generation = slot_word((unsigned)use, 1);
}

void keymap_store_changed(uint32_t now)
{
    s_timer = true;
    s_changed_at = now;
}

/* Any failed word: the slot stays uncommitted; retried as if Vial had just changed something (deliberate
 * difference from the reference, which dropped the save). */
static void abort_failed(uint32_t now)
{
    s_running = false;
    keymap_store_changed(now);
}

static void start_save(void)
{
    unsigned cand = s_active == 1 ? 0u : (s_active == 0 ? 1u : 0u);
    if (!slot_writable(cand)) {
        if (s_active >= 0 || !slot_writable(1)) {
            return; /* dropped silently; retried only after the next change */
        }
        cand = 1;
    }
    s_generation++;
    s_sum = keymap_store_checksum(s_generation, &keymap_ram);
    s_target = (uint8_t)cand;
    s_step = 0;
    s_running = true;
}

void keymap_store_service(uint32_t now)
{
    if (s_timer && (uint32_t)(now - s_changed_at) >= KM_SAVE_DELAY_MS) {
        s_timer = false;
        s_pending = true;
    }
    if (!s_running) {
        if (!s_pending) {
            return;
        }
        s_pending = false;
        start_save();
        if (!s_running) {
            return;
        }
    }
    uint32_t base = slot_addr(s_target);
    bool ok = true;
    if (s_step == 0u) {
        ok = eeprom_word_write(base + 12u, 0u); /* uncommit first */
    } else if (s_step == 1u) {
        ok = eeprom_word_write(base, KM_MAGIC);
    } else if (s_step == 2u) {
        ok = eeprom_word_write(base + 4u, s_generation);
    } else if (s_step == 3u) {
        ok = eeprom_word_write(base + 8u, s_sum);
    } else if (s_step < STEP_COMMIT) {
        ok = eeprom_word_write(base + 4u * s_step, ram_word(s_step - 4u)); /* live from RAM */
    } else {
        if (slot_sum(s_target) != s_sum) { /* Vial changed something during the save: start over */
            s_running = false;
            s_pending = true;
            return;
        }
        if (!eeprom_word_write(base + 12u, KM_COMMIT)) {
            abort_failed(now);
            return;
        }
        s_active = (int8_t)s_target;
        s_running = false;
        return;
    }
    if (!ok) {
        abort_failed(now);
        return;
    }
    s_step++;
}

int keymap_store_active_slot(void) { return s_active; }
uint32_t keymap_store_generation(void) { return s_generation; }
bool keymap_store_busy(void) { return s_timer || s_pending || s_running; }

#endif
