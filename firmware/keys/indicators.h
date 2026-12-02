/*
 * The two LEDs (archived-docs/20261202/spec/indicators.md): the output rule as a pure function (host-tested), plus the refresh
 * glue (keys/key_task.c) that gathers the inputs and drives PA8/PA9.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef KEYS_INDICATORS_H
#define KEYS_INDICATORS_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t now;             /* tick ms */
    bool power_saving_active; /* indicators.md 4 rule 1 */
    int presence;             /* 0 none, 1 chord held, 2 grant/confirm, 3 conflict, 4 request waiting */
    bool ansi;                /* main: layer 3 in the active set */
    uint8_t mode[2];          /* LED modes 0-4 */
    bool caps;                /* host Caps Lock */
    uint16_t layers;          /* active set */
    int default_layer;        /* -1 none */
    bool suspended;           /* USB suspended */
} ind_inputs_t;

/* indicators.md 4. `on[i]` = the pin level of LED i. Returns the time of the next pattern edge (the next
 * multiple of 250, 500 or 1000 ms of a time-driven pattern shown now), or 0 if none is shown. The hybrid
 * override (rule 2) is asked through output_led_override (keys/output.h). */
uint32_t indicators_compute(const ind_inputs_t *in, bool on[2]);

/* ---- glue (target) --------------------------------------------------------------------------------- */

/* Gather the inputs, drive both pins (critical section). Returns when the key task must refresh next: the
 * earlier of the next pattern edge and now + the hybrid refresh period. Called by the key task every loop and by
 * the USB task on mount, resume, suspend and host LED reports. */
uint32_t indicators_refresh(uint32_t now);

/* Host LED output report, interface 0 (usb.md 6): bit 1 = Caps Lock. Never cleared (indicators.md 3). */
void indicators_set_host_leds(uint8_t leds);

#endif /* KEYS_INDICATORS_H */
