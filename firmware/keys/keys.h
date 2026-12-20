/*
 * Key processing (archived-docs/20261202/spec/keys.md): row events -> key edges -> layers, keycodes, keyboard state, consumer
 * usages and actions. Pure logic, run by the key task (keys/key_task.c) and compiled on the host for the tests.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef KEYS_KEYS_H
#define KEYS_KEYS_H

#include <stdbool.h>
#include <stdint.h>

#include "keycodes.h"
#include "keys_report.h"

/* Reset all RAM state (layers, keyboard state, remembered codes, row copies). Called at key-task start. */
void keys_init(void);

/* One matrix row message (tasks.md "Row event content"): row 0-4 (others are ignored), its full 15-bit column
 * state, and whether it is the first changed row of a scan pass. Expands into edges (columns ascending, only
 * changed bits) and processes them in order. */
void keys_row(unsigned row, uint16_t cols, bool first, uint32_t now);

/* The matrix queue is drained: flush the batched keyboard state (keys.md 6.3). */
void keys_round_end(void);

/* ---- State other modules read (keys.md 5.1, 7.1) --------------------------------------------------- */

uint16_t keys_layer_state(void); /* the active set; never empty */
int keys_default_layer(void);    /* -1 = none */
uint8_t keys_mods(void);         /* current modifier byte of the keyboard state */

/* ---- Services for ikarosu's modules (keys.md 10) ---------------------------------------------------- */

/* Add or remove one held reference on a layer (ANSI mode: layer 3). */
void keys_layer_hold(unsigned layer, bool add);
/* Immediate path: flush any batch, press/release a keyboard usage 0x01-0xBF, produce a change if the state
 * changed, announce it (keys.md 6.2). */
void keys_send_usage(uint8_t usage, bool pressed, uint32_t now);
#if !defined(IKAROSU_VARIANT_RECOVERY)
/* Main, 1.1.3 (replaces keys.md 10's change of real modifiers by mask): hide the modifiers in `mask` from the
 * host until the next call (0 = hide none); flush, produce a change if the modifier byte changed. Reference
 * counts are untouched, so showing them again gives exactly what is held. Not announced. */
void keys_lift_mods(uint8_t mask);
/* Main: end the held keys that the press of a usage ends (modified keys, ANSI translations), as their release
 * would; flush first. */
void keys_end_held(uint32_t now);
#endif

/* ---- Provided by the glue (keys/key_task.c on the target, the test harness on the host) --------------- */

/* Observer 1 (keys.md 3.2): the presence chord sees every edge, key index or KEY_NONE. Never consumes. */
void keys_hook_presence(int k, bool pressed, uint32_t now);
/* Main: every usage that reaches the report state is announced to bada-tide (keys.md 6.2). */
void keys_hook_key_sent(uint16_t usage, bool pressed, uint32_t now);
/* Main: re-evaluate whether bada-tide must refuse (ANSI mode on or Bluetooth output). */
void keys_hook_tide_sync(void);
/* Reset keycode 0x7C00: immediate MCU reset (platform_reboot). */
void keys_hook_reset(void);

#if !defined(IKAROSU_VARIANT_RECOVERY)
/* ANSI mode (keys/ansi.c; keys.md 9). */
bool ansi_on(void);
bool ansi_observe(int k, bool pressed, uint32_t now);         /* observer 2: true = consumed */
bool ansi_key_hook(uint32_t code, bool pressed, uint32_t now); /* key hook 1: true = claimed */
void ansi_init(void);
void ansi_end(uint32_t now); /* end the held translated keys, as their release would (keys_end_held) */
#endif

#endif /* KEYS_KEYS_H */
