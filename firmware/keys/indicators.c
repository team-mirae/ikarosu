/*
 * LED output rule (indicators.md 4) and next-edge timing (5).
 *
 * SPDX-License-Identifier: MIT
 */
#include "indicators.h"

#include "output.h"

/* Earliest pending edge of a pattern with this period. */
static void edge_at(uint32_t now, uint32_t period, uint32_t *next)
{
    uint32_t e = (now / period + 1u) * period;
    if (*next == 0u || (int32_t)(e - *next) < 0) {
        *next = e;
    }
}

static bool phase_even(uint32_t now, uint32_t period) { return ((now / period) & 1u) == 0u; }

uint32_t indicators_compute(const ind_inputs_t *in, bool on[2])
{
    uint32_t next = 0;
    const uint32_t t = in->now;
    for (unsigned i = 0; i < 2u; i++) {
        bool v = false;
        if (in->power_saving_active) { /* 1 */
            v = false;
        } else if (output_led_override(i, t, &v)) { /* 2: hybrid */
        } else if (in->presence == 3) { /* 3: conflict: blue off, orange fast blink */
            if (i == 1u) {
                v = phase_even(t, 250u);
                edge_at(t, 250u, &next);
            }
        } else if (i == 0u && in->presence == 1) {
            v = true;
        } else if (i == 0u && in->presence == 2) {
            v = phase_even(t, 250u);
            edge_at(t, 250u, &next);
        } else if (i == 0u && in->presence == 4) {
            v = phase_even(t, 500u);
            edge_at(t, 500u, &next);
        } else if (i == 1u && in->ansi) {
            v = phase_even(t, 1000u);
            edge_at(t, 1000u, &next);
        } else { /* 4: mode */
            switch (in->mode[i]) {
            case 1: /* heartbeat */
                v = !phase_even(t, 500u);
                edge_at(t, 500u, &next);
                break;
            case 2:
                v = in->caps;
                break;
            case 3: /* Fn: layer 1 or 3 */
                v = (in->layers & ((1u << 1) | (1u << 3))) != 0;
                break;
            case 4:
                v = in->default_layer == 2;
                break;
            default:
                v = false;
                break;
            }
        }
        on[i] = v && !in->suspended && !in->power_saving_active;
    }
    return next;
}
