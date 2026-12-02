/*
 * The radio record (archived-docs/20261202/spec/usb.md 7.5 sub 0x05, added 2026-12-01 after the first battery test): counters, the
 * link state at the latest event and the last 8 events of the radio link, kept in RAM that the startup code does
 * not clear (.noinit), so they survive a reset (not a power loss). A magic word and a CRC-16/CCITT-FALSE protect
 * it; a bad one at boot clears it. Written in both variants whatever DIP SW5 says; read out (sub 0x05) only with
 * SW5 ON (pfu_channel.c).
 *
 * The request log (usb.md 7.5 sub 0x06, added 2026-12-01 after the second battery test) lives in the same store,
 * under the same magic and CRC, and is cleared with the record: the last 18 profile/power key presses, control
 * requests (queued, refused with the reason, polled, completed, replaced, dropped or stale), notifications,
 * pairing, output and power-source changes.
 *
 * Pure logic, compiled on the host for the tests. Writers: the SPI1 interrupt (through hybrid_link.c) and the scan
 * task inside LINK_LOCK(). Every writer marks the record dirty; the scan task re-seals it (CRC) from its pass, and
 * every reset this firmware makes seals it first (platform_hook_pre_reset, hybrid_hw.c).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef RADIO_RECORD_H
#define RADIO_RECORD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RREC_VERSION 1u          /* sub 0x05 byte 0 (usb.md: 1); the store's layout is told apart by the magic */
#define RREC_MAGIC   0x32524543u /* "CER2" in memory order: the store with the request log (was "CERR", 68 B) */
#define RREC_SIZE    56u         /* reply data bytes (usb.md 7.5 sub 0x05) */
#define RREC_EVENTS  8u

/* Event codes (usb.md 7.5). */
#define RREC_EV_HELLO    1u
#define RREC_EV_COMMAND  2u
#define RREC_EV_REPLY    3u
#define RREC_EV_NOTIFY   4u
#define RREC_EV_PULSE    5u
#define RREC_EV_TIMEOUT  6u
#define RREC_EV_OVERRUN  7u
#define RREC_EV_OVERFLOW 8u
#define RREC_EV_OUTPUT   9u
#define RREC_EV_POWER    10u
#define RREC_EV_OFF      11u
#define RREC_EV_STOP     12u
#define RREC_EV_WAKE     13u
#define RREC_EV_RESET    14u

/* Link state (byte 26). */
#define RREC_LINK_NO_HELLO 0u
#define RREC_LINK_IDLE     1u
#define RREC_LINK_PENDING  2u
#define RREC_LINK_POLLED   3u
#define RREC_LINK_REPLY    4u

/* Flags (byte 29). */
#define RREC_F_PAIRING   0x01u
#define RREC_F_CONNECTED 0x02u
#define RREC_F_OFF       0x04u
#define RREC_F_STOP_SEEN 0x08u
#define RREC_F_HELLO     0x10u

/* Reset cause (byte 2): low nibble from the RCC_CSR reset flags, high nibble the reason this firmware gave
 * before it reset the MCU itself (platform.h PLATFORM_RESET_*, 0 = none recorded). Codes in firmware/QUESTIONS.md
 * "radio record 2026-12-01" (platform.md has no table of reset-cause codes yet). */
#define RREC_HW_NONE  0u
#define RREC_HW_LPWR  1u
#define RREC_HW_WWDG  2u
#define RREC_HW_IWDG  3u
#define RREC_HW_SOFT  4u
#define RREC_HW_POR   5u
#define RREC_HW_PIN   6u
#define RREC_HW_OBL   7u
#define RREC_HW_FW    8u

/* The 56 reply bytes, in their reply order (little-endian, no padding: checked below). */
typedef struct {
    uint8_t version;      /* 0 */
    uint8_t resets;       /* 1: resets survived since the record was cleared */
    uint8_t cause;        /* 2 */
    uint8_t power;        /* 3: 1 battery, 0 USB, at the latest event */
    uint32_t rx_bytes;    /* 4-7 */
    uint16_t exchanges;   /* 8-9 */
    uint16_t pulses;      /* 10-11 */
    uint16_t suppressed;  /* 12-13 */
    uint16_t timeouts;    /* 14-15 */
    uint16_t spi_errors;  /* 16-17 */
    uint16_t overflows;   /* 18-19 */
    uint16_t queued;      /* 20-21 */
    uint16_t fetched;     /* 22-23 */
    uint8_t last_cmd;     /* 24 */
    uint8_t last_notify;  /* 25 */
    uint8_t link_state;   /* 26 */
    uint8_t output;       /* 27: 0 USB, 1 Bluetooth */
    uint8_t profile;      /* 28: 0-3, 0xFF none */
    uint8_t flags;        /* 29 */
    uint16_t ms_since_rx; /* 30-31: stored at the latest seal (and at a reset); live in a reply */
    uint8_t ring[RREC_EVENTS][3]; /* 32-55: code, ms since boot (u16 LE); slot `head` is the oldest */
} rrec_data_t;

_Static_assert(sizeof(rrec_data_t) == RREC_SIZE, "radio record: 56 bytes");
_Static_assert(offsetof(rrec_data_t, rx_bytes) == 4 && offsetof(rrec_data_t, exchanges) == 8 &&
                   offsetof(rrec_data_t, fetched) == 22 && offsetof(rrec_data_t, last_cmd) == 24 &&
                   offsetof(rrec_data_t, ms_since_rx) == 30 && offsetof(rrec_data_t, ring) == 32,
               "radio record layout (usb.md 7.5 sub 0x05)");

/* ---- the request log (usb.md 7.5 sub 0x06) ---------------------------------------------------------------- */

#define RLOG_SIZE    58u /* reply data bytes */
#define RLOG_ENTRIES 18u

/* Events (argument). */
#define RLOG_KEY_PROFILE 0x10u /* profile key pressed (keycode - 0x7E00): 0x7E02-0x7E09, 0x7E0D, 0x7E0F */
#define RLOG_KEY_OTHER   0x11u /* power/display/output key pressed (keycode - 0x7E00): 0x7E0A-0C, 0E, 10, 11 */
#define RLOG_QUEUED      0x20u /* request queued (kind, high nibble slot) */
#define RLOG_REFUSED     0x21u /* request refused (reason << 4 | the pending request's kind for reason 2) */
#define RLOG_POLLED      0x22u /* request polled by the radio, first poll only (kind) */
#define RLOG_COMPLETED   0x23u /* request completed by the follow-up (kind) */
#define RLOG_REPLACED    0x24u /* request replaced (old kind) */
#define RLOG_DROPPED     0x25u /* request dropped by a timeout or a link reset, or pending > 10 s (kind) */
#define RLOG_NOTIFY      0x30u /* notification (the full value byte after 0x83) */
#define RLOG_PAIRING     0x31u /* pairing state change (1 on, 0 off) */
#define RLOG_OUTPUT      0x40u /* output change (0 USB, 1 Bluetooth) */
#define RLOG_POWER       0x41u /* power-source change (0 USB, 1 battery) */

/* Refusal reasons (high nibble of the 0x21 argument). */
#define RLOG_R_NO_HELLO 1u
#define RLOG_R_PENDING  2u /* low nibble: the pending request's kind */
#define RLOG_R_SLOT     3u
#define RLOG_R_OFF      4u
#define RLOG_R_OTHER    5u

#define RLOG_STALE_MS 10000u /* a request pending longer is logged once as 0x25 (kept) */

/* As stored: entries in ring order (`oldest` is the slot of the oldest one); a read rotates them oldest first. */
typedef struct {
    uint8_t used;     /* 0: entries used, 0-18 */
    uint8_t oldest;   /* 1: ring slot of the oldest entry, 0-17 */
    uint16_t refused; /* 2-3: requests refused since cleared, saturating */
    uint8_t e[RLOG_ENTRIES][3]; /* 4-57: event, argument, ms since boot / 256 */
} rlog_t;

_Static_assert(sizeof(rlog_t) == RLOG_SIZE && offsetof(rlog_t, e) == 4, "request log: 58 bytes (usb.md 7.5 sub 0x06)");

/* The .noinit image. The CRC covers everything before it (magic, record, its ring state, the request log). */
typedef struct {
    uint32_t magic;
    rrec_data_t d;
    uint8_t head;     /* next ring slot (0-7) = the oldest entry */
    uint8_t why;      /* software reset reason recorded before a reset by this firmware, 0 = none */
    uint8_t csr_prev; /* RCC_CSR reset flags (bits 24-31) seen at the latest boot */
    uint8_t pad;
    rlog_t log;       /* 64-121 */
    uint16_t crc;
    uint16_t pad2;
} rrec_store_t;

#define RREC_CRC_LEN 122u
_Static_assert(offsetof(rrec_store_t, log) == 64 && offsetof(rrec_store_t, crc) == RREC_CRC_LEN &&
                   sizeof(rrec_store_t) == 128,
               "radio record store layout");

extern rrec_store_t rrec;
extern volatile uint8_t rrec_power;  /* the power source now (1 battery), copied into byte 3 at each event */
extern volatile uint8_t rrec_output; /* the output now (1 Bluetooth), copied into byte 27 at each event */

/* CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflection, no final XOR). */
uint16_t rrec_crc16(const uint8_t *p, uint32_t len);

/* Writers (interrupt, or the scan task inside LINK_LOCK()). */
void rrec_event(uint8_t code, uint32_t now);
void rrec_rx_byte(uint32_t now);
static inline void rrec_mark(void);
#define RREC_INC16(field) do { if (rrec.d.field != 0xFFFFu) { rrec.d.field++; } rrec_mark(); } while (0)

/* Boot (scan task start): `csr` = RCC_CSR. Valid record: resets survived + 1 (saturating), reset cause, event 14;
 * the state bytes (3, 24-29) keep what they held at the reset until the next event. Invalid (magic, version or
 * CRC): cleared, only the reset cause stored. Sealed either way. */
void rrec_boot(uint32_t csr, uint32_t now);

/* Re-seal from the scan task, every pass: when dirty and >= 250 ms since the last seal, or every 1000 ms. Every
 * reset the firmware makes, and STOP, seal first; only a reset it did not make (power cut, battery pulled) can
 * lose the last 250 ms of updates. */
void rrec_service(uint32_t now);

/* Seal now (interrupts masked by the caller or not needed). */
void rrec_seal(uint32_t now);

/* Before a reset this firmware makes: remember why (platform.h PLATFORM_RESET_*), seal. */
void rrec_pre_reset(uint8_t why, uint32_t now);

/* Request log writers (interrupt, or a task inside LINK_LOCK()). `now` = tick ms; stored as now / 256. */
void rlog_put(uint8_t event, uint8_t arg, uint32_t now);
/* A refused request: counted (saturating) and logged as 0x21 with `arg` (reason << 4 | kind). */
void rlog_refused(uint8_t arg, uint32_t now);
/* The 58 reply bytes (sub 0x06): entries oldest first, unused ones 0. */
void rlog_read(uint8_t out[RLOG_SIZE]);

/* Clear (sub 0x03): counters, state, events and the request log; the latest boot's reset cause is kept. */
void rrec_clear(uint32_t now);

/* The 56 reply bytes at `now`: the ring oldest first, ms_since_rx live if a byte arrived since this boot. */
void rrec_read(uint8_t out[RREC_SIZE], uint32_t now);

/* Reset-cause code from RCC_CSR flags (bits 24-31) and the flags seen at the previous boot. */
uint8_t rrec_hw_cause(uint8_t flags, uint8_t prev);

/* usb/pfu_diag.h: sub 0x05 and 0x06 read, sub 0x03 clears (the USB task). */
void hyb_diag_radio_record(uint8_t out[RREC_SIZE]);
void hyb_diag_request_log(uint8_t out[RLOG_SIZE]);
void hyb_diag_radio_clear(void);

/* Provided elsewhere: tick ms (hybrid_hw.c on the target; the test harnesses on the host). */
uint32_t rrec_now(void);
/* Called after a sub 0x03 clear so the state bytes show the live link at once (hybrid_task.c; weak no-op). */
void rrec_hook_refresh(void);

/* ---- inline ------------------------------------------------------------------------------------------- */

extern volatile bool rrec_dirty;
static inline void rrec_mark(void) { rrec_dirty = true; }

#endif /* RADIO_RECORD_H */
