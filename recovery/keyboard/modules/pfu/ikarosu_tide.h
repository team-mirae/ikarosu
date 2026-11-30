/* bada-tide v2, keyboard side: see ikarosu_tide.c and docs/tide.md. */
#ifndef IKAROSU_TIDE_H
#define IKAROSU_TIDE_H

#include <stdint.h>

#define TIDE_MAJOR 2
#define TIDE_MINOR 1
#define TIDE_FEATURES 0x71 /* bit 0 key events, 4 take, 5 paired sessions with encrypted events, 6 unpair one */
#define TIDE_LEASE_MS 3000U
#define TIDE_BLOCK_MS 10000U /* backstop: hello refused this long after another program used the channel */
#define TIDE_QUEUE 6
#define TIDE_SLOTS 4         /* paired computers */

/* Provided by the platform (pfu_usb.c on the keyboard, tide_cli.c on the host). */
int ikarosu_random(uint8_t *out, unsigned n);                  /* 1 = filled with true random bytes */
int ikarosu_pair_load(unsigned slot, uint8_t key[32]);         /* 1 = slot holds a key */
int ikarosu_pair_store(unsigned slot, const uint8_t key[32]);  /* all-zero key erases; 1 = ok */
int ikarosu_tide_presence(int unpair, uint32_t tag);           /* the presence chord (PRESENCE_PAIR) */

/* Handles one vendor request if it is a tide command (AA AA F1 ...): fills a 64-byte reply, returns 1.
 * `len` is the report's length. May run the crypto (a few ms): not inside a critical section. */
int ikarosu_tide_handle(const uint8_t *req, unsigned len, uint8_t *reply, uint32_t now_ms);
/* 1 while a paired harness holds the lease. */
int ikarosu_tide_active(uint32_t now_ms);

/* A key the keyboard sent (dmk key_sent hook): queued if it is a language key and a lease holds. */
void ikarosu_tide_key(uint16_t usage, int pressed, uint8_t mods, uint32_t now_ms);
/* The next key event as a 64-byte report (payload encrypted); 0 if there is none (or no lease). */
int ikarosu_tide_next_event(uint8_t *report, uint32_t now_ms);
/* 1 if a lease holds and the harness takes this usage: leave it out of the USB keyboard reports. */
int ikarosu_tide_taken(uint16_t usage, uint32_t now_ms);
/* Another vendor command arrived (keymap tool, CLI): end the lease and refuse hello for TIDE_BLOCK_MS. */
void ikarosu_tide_other_command(uint32_t now_ms);
/* While on (ANSI compatibility mode, Bluetooth output): end the lease and refuse hello (status 4). */
void ikarosu_tide_refuse(int on);

#endif
