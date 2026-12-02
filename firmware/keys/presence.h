/* Physical presence (docs/presence.md): A S D F held, every other key released, for 2 s.
 * Gated requests (E0, tide pairing, Vial unlock) are refused until the chord confirms them. Portable core
 * (time passed in, host-tested); the keyboard glue is in keys/key_task.c. */
#ifndef KEYS_PRESENCE_H
#define KEYS_PRESENCE_H

#include <stdint.h>

typedef enum {
    PRESENCE_NONE = 0,
    PRESENCE_E0 = 1,   /* hand over to PFU's updater (install firmware) */
    PRESENCE_PAIR = 2, /* bada-tide pairing / unpairing; tag = the request's key fingerprint */
    PRESENCE_VIAL = 3, /* Vial unlock (keymap and settings writes) */
    PRESENCE_VIAL_CRITICAL = 4, /* a Vial write that adds, changes or removes a way to reach a hardware function */
} presence_kind_t;

#define PRESENCE_HOLD_MS 2000U      /* chord hold time */
#define PRESENCE_PENDING_MS 15000U  /* a refused request waits this long for the chord */
#define PRESENCE_GRANT_MS 10000U    /* after the chord, the request must come again within this */
#define PRESENCE_CONFLICT_MS 15000U /* two different requests: both refused for this long */

/* Key indices (keys.md 11.1) of A, S, D, F. */
#define PRESENCE_POS_A 30
#define PRESENCE_POS_F 33

/* A physical key changed (before the keymap). */
void presence_key(int pos, int pressed, uint32_t now);
/* Advances the chord timer; call at least every 250 ms and on key events. */
void presence_poll(uint32_t now);
/* A gated request. 1 = allowed now (the grant is used up); 0 = refused, recorded as pending: hold the chord,
 * then send it again within PRESENCE_GRANT_MS. A different request pending meanwhile cancels both. */
int presence_request(presence_kind_t kind, uint32_t tag, uint32_t now);
/* DIP SW1 (archived-docs/20261202/spec/dip.md): 1 = ON = every request is granted at once (presence_request returns 1 and the
 * grant hook runs, as if the chord had just been held). Read at each request. Weak default 0. */
int presence_bypass_switch(void);
/* For Vial's unlock poll: ms the chord has been held (0 if not held). */
uint32_t presence_held_ms(uint32_t now);
/* Called when the chord confirms a pending request; the platform may take the grant at once (return 1), e.g.
 * Vial unlocks immediately instead of waiting for the next request. Weak default: 0. */
int presence_grant_hook(presence_kind_t kind, uint32_t now);
/* LED state: 3 conflict, 2 grant open, 1 chord held, 4 a request is waiting for the chord, else 0. */
int presence_led_state(uint32_t now);


/* ---- Glue for task context (keys/key_task.c): the same calls under an interrupt-masking critical section, with
 * the tick as the time. Every user outside the key task goes through these. ---------------------------------- */
int presence_request_now(presence_kind_t kind, uint32_t tag);
uint32_t presence_held_ms_now(void);
int presence_led_state_now(void);
void presence_poll_now(void);

#endif
