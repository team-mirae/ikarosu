/*
 * ikarosu recovery image: PFU HHKB Keymap Tool protocol (vendor HID interface, 64-byte reports).
 * Portable: no hardware access, compiled both for the keyboard and for host tests.
 *
 * Framing (from openhhkb captures and the stock A2.49 dispatcher at 0x0801aa20):
 *   request  AA AA <cmd> <chunk> <len> <payload...>
 *   reply    55 55 <cmd> <status> <chunk> <len> <payload...>   status 0 = ok, 1 = error
 */
#ifndef PFU_PROTO_H
#define PFU_PROTO_H

#include <stddef.h>
#include <stdint.h>

#define PFU_REPORT_LEN 64
#define PFU_MAX_REPLIES 3

typedef struct {
    const char *type_number;   /* 20 bytes on the wire, e.g. "PD-KB820BS" */
    const char *revision;      /* 4 bytes, e.g. "A7" */
    const char *serial;        /* 16 bytes */
    const char *version;       /* ikarosu's version, e.g. "1.0.0-abc1234": the splash shows it up to the first '-' */
    uint8_t app_version[4];    /* printed "%X%x.%x%x": 0A 02 00 00 = "A2.00" (PFU's version; the updater compares it) */
    uint8_t boot_version[4];   /* 0B 02 02 06 = "B2.26" */
    uint8_t keyboard_mode;     /* 0x06 GetKeyboardMode: active keymap profile (1 = Mac) */
    uint8_t sleep_setting;     /* 0x09 */
} pfu_identity_t;

typedef enum {
    PFU_ACTION_NONE = 0,
    PFU_ACTION_ENTER_UPDATER, /* E0 acked: hand over to the stock Bank 1 updater */
} pfu_action_t;

/*
 * Handle one output report. `dipsw` is the DIP switch state, bit i = SW(i+1) ON.
 * Fills up to PFU_MAX_REPLIES reports into `replies` (PFU_MAX_REPLIES * 64 bytes) and returns
 * how many to send. Keymap and settings writes are refused (status 1); GetKeymap reports pfu_banner().
 */
int pfu_handle_report(const pfu_identity_t *id, uint8_t dipsw, const uint8_t *req, size_t req_len,
                      uint8_t *replies, pfu_action_t *action);

/* E0 is accepted only when this returns 1: the user confirmed it with the presence chord (docs/presence.md).
 * Otherwise E0 answers status PFU_STATUS_PRESENCE and the request waits for the chord. */
int pfu_e0_allowed(void);
#define PFU_STATUS_PRESENCE 0x02

/* The 128-byte keymap GetKeymap reports: version, "ikarosu", ".teammirae", ".com" (see pfu_proto.c). */
void pfu_banner(const char *version, uint8_t km[128]);

#endif
