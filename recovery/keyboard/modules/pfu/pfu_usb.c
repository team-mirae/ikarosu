/*
 * ikarosu recovery image: stock HHKB-Hybrid USB identity, HID reports and the PFU vendor channel.
 * Replaces dmk's usb_descriptors.c when IKAROSU_USB is defined (patches/0001).
 *
 * Device, configuration and HID report descriptors are byte-identical to the test keyboard's
 * (PD-KB820WS A8, A2.49), read 2026-11-27: recovery/tests/reference/pd-kb820ws-a249-descriptors.json.
 * Strings: openhhkb scan + ioreg (iInterface 5/6).
 * 04fe:0022 "PFU Limited" / "HHKB-Hybrid", USB 1.1, three HID interfaces:
 *   0 "keyboard"     boot keyboard, 8-byte report, EP 0x81
 *   1 "Multi-Media"  report 1 consumer bits, 2 NKRO bitmap, 3 app-launch/media bits, 4 next track, EP 0x82
 *   2 (vendor)       0xFF00/0x01, 64 bytes each way, EP 0x83 IN / 0x04 OUT: PFU keymap-tool protocol
 */
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "tusb.h"

#include "config.h"
#include "dip_switch.h"
#include "app_usb_hid.h"
#include "hooks.h"
#include "keymap_generated.h"
#include "led.h"
#include "pfu_proto.h"
#include "ikarosu_unit.h"
#include "rgb.h"
#include "stm32l072xx.h"

/* ---- identity --------------------------------------------------------------------------- */

/* Type, revision and serial come from ikarosu_unit.h, which scripts/build.sh generates from
 * local/test-keyboard.json (read from the unit by tools/kbid.py). Each build is bound to one physical
 * keyboard and identifies as it, so tools/kbid.py --check still recognises the unit while our image
 * runs. Boot version B2.26 as on the unit (Bank 1 is never touched).
 * The application version is deliberately older than A2.49, in case the official tool refuses
 * a manually loaded .hfb that isn't newer than the installed version. */
static const pfu_identity_t s_identity = {
    .type_number = IKAROSU_UNIT_TYPE,
    .revision = IKAROSU_UNIT_REVISION,
    .serial = IKAROSU_UNIT_SERIAL,
    .app_version = {0x0A, 0x02, 0x00, 0x00},  /* A2.00 */
    .boot_version = {0x0B, 0x02, 0x02, 0x06}, /* B2.26 */
    .keyboard_mode = 0x01,                    /* Mac profile */
    .sleep_setting = 0x3C,
};

/* ---- build manifest ---------------------------------------------------------------------
 * Read by the ikarosu CLI from the .hfb before installing: which keyboard this build is bound to,
 * and whether it presents a non-stock USB identity. Layout (packed, little-endian):
 *   0  magic "IKAROSU-MANIFEST" (16)   16 format version (1)   17 flags (bit 0: USB identity override,
 *      bit 1: NKRO report descriptor, not stock)
 *   18 VID (2)   20 PID (2)   22 keyboard country code   23 type number (20)   43 revision (4)   47 serial (16) */
#ifdef IKAROSU_NKRO_REPORT2
#define IKAROSU_MF_NKRO 0x02 /* report descriptor differs from stock: report 2 is a bitmap */
#else
#define IKAROSU_MF_NKRO 0x00
#endif
#ifdef IKAROSU_HID_OVERRIDE
#define IKAROSU_MF_FLAGS (0x01 | IKAROSU_MF_NKRO)
#define IKAROSU_MF_VID IKAROSU_HID_VID
#define IKAROSU_MF_PID IKAROSU_HID_PID
#define IKAROSU_MF_COUNTRY IKAROSU_HID_COUNTRY
#else
#define IKAROSU_MF_FLAGS (0x00 | IKAROSU_MF_NKRO)
#define IKAROSU_MF_VID 0x04FE
#define IKAROSU_MF_PID 0x0022
#define IKAROSU_MF_COUNTRY 15
#endif
typedef struct __attribute__((packed)) {
    char magic[16];
    uint8_t format, flags;
    uint16_t vid, pid;
    uint8_t country;
    char type_number[20], revision[4], serial[16];
} ikarosu_manifest_t;
_Static_assert(sizeof(ikarosu_manifest_t) == 63, "manifest layout");
__attribute__((used)) const ikarosu_manifest_t ikarosu_manifest = {
    {'I', 'K', 'A', 'R', 'O', 'S', 'U', '-', 'M', 'A', 'N', 'I', 'F', 'E', 'S', 'T'},
    1, IKAROSU_MF_FLAGS, IKAROSU_MF_VID, IKAROSU_MF_PID, IKAROSU_MF_COUNTRY,
    IKAROSU_UNIT_TYPE, IKAROSU_UNIT_REVISION, IKAROSU_UNIT_SERIAL,
};

/* ---- descriptors (stock) ---------------------------------------------------------------- */

static const uint8_t desc_device[18] = {18, 1, 0x10, 0x01, 0, 0, 0, 64, 0xFE, 0x04, 0x22, 0x00, 0x01, 0x00, 1, 2, 0, 1};

/* bmAttributes 0xA0 (bus powered, remote wakeup), 100 mA; if0 country code 0x0F (Japan); all EPs 1 ms. */
static const uint8_t desc_configuration[91] = {
    0x09, 0x02, 0x5b, 0x00, 0x03, 0x01, 0x00, 0xa0, 0x32, 0x09, 0x04, 0x00, 0x00, 0x01, 0x03, 0x01, 0x01, 0x05,
    0x09, 0x21, 0x11, 0x01, 0x0f, 0x01, 0x22, 0x41, 0x00, 0x07, 0x05, 0x81, 0x03, 0x08, 0x00, 0x01, 0x09, 0x04,
    0x01, 0x00, 0x01, 0x03, 0x00, 0x00, 0x06, 0x09, 0x21, 0x11, 0x01, 0x00, 0x01, 0x22, 0x8e, 0x00, 0x07, 0x05,
    0x82, 0x03, 0x20, 0x00, 0x01, 0x09, 0x04, 0x02, 0x00, 0x02, 0x03, 0x00, 0x00, 0x00, 0x09, 0x21, 0x11, 0x01,
    0x00, 0x01, 0x22, 0x22, 0x00, 0x07, 0x05, 0x83, 0x03, 0x40, 0x00, 0x01, 0x07, 0x05, 0x04, 0x03, 0x40, 0x00,
    0x01};

static const uint8_t hid_report0[65] = {
    0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01,
    0x95, 0x08, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x05, 0x75, 0x01, 0x05, 0x08, 0x19, 0x01,
    0x29, 0x05, 0x91, 0x02, 0x95, 0x01, 0x75, 0x03, 0x91, 0x03, 0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x26, 0xff,
    0x00, 0x05, 0x07, 0x19, 0x00, 0x2a, 0xff, 0x00, 0x81, 0x00, 0xc0};
static const uint8_t hid_report1[142] = {
    0x05, 0x01, 0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01, 0x85, 0x01, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08,
    0x09, 0x6f, 0x09, 0x70, 0x09, 0x30, 0x09, 0xb7, 0x09, 0xe2, 0x09, 0xe9, 0x09, 0xea, 0x09, 0xb8, 0x81, 0x02,
    0xc0, 0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0x85, 0x02, 0x05, 0x07, 0x95, 0x01, 0x75, 0x08, 0x81, 0x03, 0x95,
    0xe8, 0x75, 0x01, 0x15, 0x00, 0x25, 0x01, 0x05, 0x07, 0x19, 0x00, 0x29, 0xe7, 0x81, 0x00, 0xc0, 0x05, 0x01,
    0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01, 0x85, 0x03, 0x15, 0x00, 0x25, 0x01, 0x95, 0x08, 0x75, 0x01, 0x0a, 0x23,
    0x02, 0x0a, 0x8a, 0x01, 0x0a, 0x92, 0x01, 0x0a, 0x83, 0x01, 0x0a, 0x94, 0x01, 0x0a, 0x2a, 0x02, 0x09, 0xcd,
    0x09, 0xb6, 0x81, 0x02, 0xc0, 0x05, 0x01, 0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01, 0x85, 0x04, 0x15, 0x00, 0x25,
    0x01, 0x95, 0x01, 0x75, 0x01, 0x09, 0xb5, 0x81, 0x02, 0x95, 0x07, 0x75, 0x01, 0x81, 0x01, 0xc0};
static const uint8_t hid_report2[34] = {
    0x06, 0x00, 0xff, 0x09, 0x01, 0xa1, 0x01, 0x09, 0x02, 0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x40,
    0x81, 0x02, 0x09, 0x03, 0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x40, 0x91, 0x02, 0xc0};

/* 0: language, 1: manufacturer, 2: product, 5/6: interface names (iInterface 5 and 6 on the real
 * keyboard, per ioreg). No serial string (iSerialNumber 0, stock). */
#ifdef IKAROSU_HID_OVERRIDE
#define STR_MANUFACTURER IKAROSU_HID_MANUFACTURER
#define STR_PRODUCT IKAROSU_HID_PRODUCT
#else
#define STR_MANUFACTURER "PFU Limited"
#define STR_PRODUCT "HHKB-Hybrid"
#endif
#ifdef VIAL
#define STR_SERIAL "vial:f64c2b3c"
#else
#define STR_SERIAL NULL
#endif
static const char *const s_strings[] = {NULL, STR_MANUFACTURER, STR_PRODUCT, STR_SERIAL, NULL, "keyboard", "Multi-Media"};
static uint16_t s_desc_str[32];

/* Descriptors as served: stock, plus the build's additions.
 *   IKAROSU_HID_OVERRIDE (archived-docs/20261202/usb-identity.md): other device IDs, keyboard country code and strings. The
 *     official tool can't see a keyboard with these IDs: the way back is SW6.
 *   VIAL (main build): a fourth HID interface for Vial/VIA (raw HID 0xFF60/0x61, 32 bytes, EP 0x85 IN /
 *     0x06 OUT) and the serial string "vial:f64c2b3c" Vial uses to find keyboards. The PFU IDs and the vendor
 *     channel stay, so the official tool and the ikarosu CLI still see the keyboard. */
#ifdef VIAL
#define VIAL_ITF 3
#define CFG_EXTRA 32
static const uint8_t desc_vial_report[] = {
    0x06, 0x60, 0xFF, 0x09, 0x61, 0xA1, 0x01,             /* Usage Page 0xFF60, Usage 0x61, Collection */
    0x09, 0x62, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x20, 0x81, 0x02, /* 32 B Input */
    0x09, 0x63, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x20, 0x91, 0x02, /* 32 B Output */
    0xC0};
static const uint8_t desc_vial_itf[CFG_EXTRA] = {
    9, 4, VIAL_ITF, 0, 2, 3, 0, 0, 0,                                          /* interface 3, HID, 2 EPs */
    9, 0x21, 0x11, 0x01, 0, 1, 0x22, sizeof(desc_vial_report), 0,              /* HID 1.11 */
    7, 5, 0x85, 3, 32, 0, 1,                                                   /* EP 5 IN, interrupt, 1 ms */
    7, 5, 0x06, 3, 64, 0, 1}; /* EP 6 OUT, 64 B so a 32 B request is a short packet that completes TinyUSB's
                                 64 B transfer (as dmk does); 32 B here answers only every second request */
#else
#define CFG_EXTRA 0
#endif
static uint8_t s_dev[sizeof(desc_device)];
static uint8_t s_cfg[sizeof(desc_configuration) + CFG_EXTRA];

uint8_t const *tud_descriptor_device_cb(void) {
    __asm__ volatile("" : : "r"(&ikarosu_manifest) : "memory"); /* keep the manifest */
    memcpy(s_dev, desc_device, sizeof(desc_device));
#ifdef IKAROSU_HID_OVERRIDE
    s_dev[8] = (uint8_t)(IKAROSU_HID_VID & 0xFF);
    s_dev[9] = (uint8_t)(IKAROSU_HID_VID >> 8);
    s_dev[10] = (uint8_t)(IKAROSU_HID_PID & 0xFF);
    s_dev[11] = (uint8_t)(IKAROSU_HID_PID >> 8);
    s_dev[12] = (uint8_t)(IKAROSU_HID_BCD & 0xFF);
    s_dev[13] = (uint8_t)(IKAROSU_HID_BCD >> 8);
#endif
#ifdef VIAL
    s_dev[16] = 3; /* iSerialNumber */
#endif
    return s_dev;
}

uint8_t const *tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    memcpy(s_cfg, desc_configuration, sizeof(desc_configuration));
#ifdef IKAROSU_HID_OVERRIDE
    s_cfg[22] = IKAROSU_HID_COUNTRY; /* interface 0 HID descriptor, bCountryCode */
#endif
#ifdef VIAL
    memcpy(s_cfg + sizeof(desc_configuration), desc_vial_itf, CFG_EXTRA);
    s_cfg[2] = (uint8_t)sizeof(s_cfg); /* wTotalLength */
    s_cfg[3] = (uint8_t)(sizeof(s_cfg) >> 8);
    s_cfg[4] = 4; /* bNumInterfaces */
#endif
    return s_cfg;
}

#ifdef IKAROSU_NKRO_REPORT2
/* Main build: stock declares report 2 as Input (Data,Array) with 232 one-bit fields, which hosts can't use
 * (each set bit reads as usage 0x01). Changing that one item to Input (Data,Var) makes it the bitmap NKRO
 * report it was evidently meant to be. Everything else stays stock. */
static uint8_t s_report1_nkro[sizeof(hid_report1)];
static const uint8_t *report1(void) {
    static const uint8_t pat[] = {0x29, 0xE7, 0x81, 0x00}; /* Usage Maximum 0xE7, Input (Data,Array) */
    if (!s_report1_nkro[0]) {
        memcpy(s_report1_nkro, hid_report1, sizeof(hid_report1));
        for (unsigned i = 0; i + sizeof(pat) <= sizeof(hid_report1); i++)
            if (!memcmp(&hid_report1[i], pat, sizeof(pat))) s_report1_nkro[i + 3] = 0x02; /* Data,Var */
    }
    return s_report1_nkro;
}
#else
static const uint8_t *report1(void) { return hid_report1; }
#endif

uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance) {
#ifdef VIAL
    if (instance == VIAL_ITF) return desc_vial_report;
#endif
    return instance == 0 ? hid_report0 : instance == 1 ? report1() : hid_report2;
}

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void)langid;
    uint8_t n;
    if (index == 0) {
        s_desc_str[1] = 0x0409;
        n = 1;
    } else {
        if (index >= sizeof(s_strings) / sizeof(s_strings[0])) return NULL;
        const char *s = s_strings[index];
        if (!s) return NULL;
        for (n = 0; s[n] && n < 31; n++) s_desc_str[1 + n] = (uint8_t)s[n];
    }
    s_desc_str[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * n + 2));
    return s_desc_str;
}

/* ---- keyboard / consumer reports ---------------------------------------------------------- */

volatile bool usb_mounted = false;

/* Keyboard reports, as stock's descriptors offer them:
 *   boot protocol (BIOS, pre-OS): the 6-key boot report on interface 0;
 *   report protocol (normal):     NKRO, report 2 on interface 1: 1 reserved byte + 232 bits for usages
 *                                 0x00-0xE7 (bit n = usage n, modifiers are 0xE0-0xE7 = byte 28).
 * dmk keeps the full bitmap next to its 6 slots (patches/0003), one snapshot per queued report. */
#ifdef IKAROSU_TIDE
#include "ikarosu_tide.h"
#include "ikarosu_presence.h"
static uint32_t tide_now(void) { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }

/* Tide is refused while ANSI mode is on or output goes to Bluetooth (the USB host must not see keys typed into
 * the Bluetooth host). Called from ANSI mode's key hooks and from the USB task. */
void ikarosu_tide_sync(void) {
    extern bool ikarosu_ansi_on(void);
    extern bool hhkb_hybrid_output_bluetooth(void);
    int refuse = ikarosu_ansi_on() || hhkb_hybrid_output_bluetooth();
    taskENTER_CRITICAL();
    ikarosu_tide_refuse(refuse);
    taskEXIT_CRITICAL();
}

/* Pairing slots: TIDE_SLOTS x (magic word + 32-byte key) at 0x08081700, after dmk's settings record (0x1500) and
 * above PFU's profile shortcut maps (0x1400 + p * 0x100, p = 0-2); zero on stock units. */
#include "ec_settings.h"
#define PAIR_BASE 0x08081700UL
#define PAIR_MAGIC 0x50444954UL /* 'TIDP' */
_Static_assert(USER_EEPROM_ADDR + sizeof(hhkb_eeprom_cal_t) <= PAIR_BASE, "pairing slots overlap dmk's settings");
_Static_assert(PAIR_BASE + TIDE_SLOTS * 36U <= 0x08081800UL, "pairing slots past the EEPROM");
static void eeprom_write_word(uint32_t addr, uint32_t value);

int ikarosu_pair_load(unsigned slot, uint8_t key[32]) {
    if (slot >= TIDE_SLOTS) return 0;
    const volatile uint32_t *p = (const volatile uint32_t *)(PAIR_BASE + slot * 36U);
    if (p[0] != PAIR_MAGIC) return 0;
    uint32_t any = 0;
    for (int i = 0; i < 8; i++) {
        uint32_t w = p[1 + i];
        any |= w;
        memcpy(key + 4 * i, &w, 4);
    }
    return any != 0;
}

int ikarosu_pair_store(unsigned slot, const uint8_t key[32]) {
    if (slot >= TIDE_SLOTS) return 0;
    uint32_t base = PAIR_BASE + slot * 36U, any = 0;
    eeprom_write_word(base, 0); /* invalid while the key is written */
    for (int i = 0; i < 8; i++) {
        uint32_t w;
        memcpy(&w, key + 4 * i, 4);
        any |= w;
        eeprom_write_word(base + 4U + 4U * i, w);
    }
    if (any) eeprom_write_word(base, PAIR_MAGIC);
    for (int i = 0; i < 8; i++) {
        uint32_t w;
        memcpy(&w, key + 4 * i, 4);
        if (((const volatile uint32_t *)(base + 4U))[i] != w) return 0;
    }
    return 1;
}

/* STM32L072 true random number generator (clocked from HSI48, which USB runs on). */
int ikarosu_random(uint8_t *out, unsigned n) {
    RCC->AHBENR |= RCC_AHBENR_RNGEN;
    RNG->CR |= RNG_CR_RNGEN;
    while (n) {
        uint32_t spins = 0;
        while (!(RNG->SR & RNG_SR_DRDY))
            if (++spins > 100000U || (RNG->SR & (RNG_SR_SECS | RNG_SR_CECS))) return 0;
        uint32_t v = RNG->DR;
        unsigned k = n < 4 ? n : 4;
        memcpy(out, &v, k);
        out += k;
        n -= k;
    }
    return 1;
}

extern int ikarosu_presence_request(presence_kind_t kind, uint32_t tag);
int ikarosu_tide_presence(int unpair, uint32_t tag) {
    return ikarosu_presence_request(PRESENCE_PAIR, unpair ? 0xFFFFFFFFUL : tag);
}
#endif

bool ikarosu_usb_send_keyboard(const USB_HID_KeyboardReport_TypeDef *r) {
#ifndef IKAROSU_NKRO_REPORT2
    /* Report 2 is declared as an array (Input Data,Array, 232 x 1 bit, logical 0-1), so a host reads every
     * set bit as usage 0x01 (ErrorRollOver) and drops all keys: verified on macOS 2026-11-27. Until we know
     * how stock uses it, keyboard input goes through the boot report only. */
    if (1) {
#else
    if (tud_hid_n_get_protocol(0) == HID_PROTOCOL_BOOT) {
#endif
        uint8_t b[8] = {r->Modifier, 0};
        memcpy(b + 2, r->Keycodes, 6);
#ifdef IKAROSU_TIDE
        for (int i = 2; i < 8; i++) /* keys a tide harness takes reach it only as events */
            if (b[i] && ikarosu_tide_taken(b[i], tide_now())) b[i] = 0;
#endif
        return tud_hid_n_report(0, 0, b, sizeof(b));
    }
    uint8_t n[1 + sizeof(r->Nkro)];
    n[0] = 0;
    memcpy(n + 1, r->Nkro, sizeof(r->Nkro));
    n[1 + (0xE0 >> 3)] |= r->Modifier;
#ifdef IKAROSU_TIDE
    static const uint8_t lang[7] = {0x35, 0x8B, 0x8A, 0x88, 0x91, 0x90, 0x39};
    for (int i = 0; i < 7; i++)
        if (ikarosu_tide_taken(lang[i], tide_now())) n[1 + (lang[i] >> 3)] &= (uint8_t)~(1U << (lang[i] & 7));
#endif
    return tud_hid_n_report(1, 2, n, sizeof(n));
}

/* Interface 1 consumer reports, as in the stock descriptor (one usage at a time; 0 = release):
 *   report 1: Brightness+, Brightness-, Power, Stop, Mute, Vol+, Vol-, Eject       (bit 0..7)
 *   report 3: AC Home, AL Email, AL Calculator, AL Config, AL Browser, AC Bookmarks,
 *             Play/Pause, Previous                                                  (bit 0..7)
 *   report 4: Next                                                                  (bit 0) */
bool ikarosu_usb_send_consumer(uint16_t usage) {
    static const uint16_t r1[8] = {0x06F, 0x070, 0x030, 0x0B7, 0x0E2, 0x0E9, 0x0EA, 0x0B8};
    static const uint16_t r3[8] = {0x223, 0x18A, 0x192, 0x183, 0x194, 0x22A, 0x0CD, 0x0B6};
    static uint8_t s_active; /* report ID currently holding a pressed bit, 0 = none */
    uint8_t id = 0, mask = 0;
    for (int i = 0; i < 8 && !id; i++) {
        if (usage == r1[i]) { id = 1; mask = (uint8_t)(1U << i); }
        else if (usage == r3[i]) { id = 3; mask = (uint8_t)(1U << i); }
    }
    if (usage == 0x0B5) { id = 4; mask = 1; }
    if (usage != 0 && !id) return true; /* not in the stock descriptor: ignore */
    if (s_active && s_active != id) { /* release whatever was pressed before */
        uint8_t zero = 0;
        if (!tud_hid_n_report(1, s_active, &zero, 1)) return false;
    }
    s_active = id;
    return id ? tud_hid_n_report(1, id, &mask, 1) : true;
}

/* IKAROSU_K_NOP keys (Fn+Q in the recovery image) do nothing. IKAROSU_K_USB (main build, Fn+Ctrl+0) selects
 * USB output: dmk only has a BT/USB toggle, which is used here only when Bluetooth output is active on USB
 * power (on battery USB isn't available). */
static bool ikarosu_process_key(uint32_t key, bool pressed) {
#ifdef IKAROSU_BT_KEYS
    if (key == IKAROSU_K_USB) {
        extern bool hhkb_hybrid_output_bluetooth(void);
        extern bool hhkb_hybrid_on_battery(void);
        extern void hhkb_hybrid_toggle_output(void);
        if (pressed && hhkb_hybrid_output_bluetooth() && !hhkb_hybrid_on_battery()) hhkb_hybrid_toggle_output();
        return true;
    }
#endif
    (void)pressed;
    return key == IKAROSU_K_NOP;
}
#ifdef IKAROSU_TIDE
/* Every key the keyboard sends (after the keymap; no mod-tap or combos in ikarosu builds): language keys become tide events
 * while a lease holds. The key itself is sent as usual. */
static void ikarosu_key_sent(uint16_t key, bool pressed) {
    extern uint8_t usb_current_mods(void);
    extern void ikarosu_tide_key(uint16_t usage, int pressed, uint8_t mods, uint32_t now_ms);
    taskENTER_CRITICAL();
    ikarosu_tide_key(key, pressed, usb_current_mods(), (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS));
    taskEXIT_CRITICAL();
}
DMK_HOOK_SUBSCRIBER(ikarosu_hooks, .process_key = ikarosu_process_key, .key_sent = ikarosu_key_sent);
#else
DMK_HOOK_SUBSCRIBER(ikarosu_hooks, .process_key = ikarosu_process_key);
#endif

/* ---- vendor channel ------------------------------------------------------------------------ */


static uint8_t s_tx[PFU_MAX_REPLIES][PFU_REPORT_LEN];
static volatile uint8_t s_tx_head, s_tx_count;
static volatile bool s_handoff_pending;
static TickType_t s_handoff_at;

static void vendor_flush(void) {
    while (s_tx_count && tud_hid_n_ready(2)) {
        if (!tud_hid_n_report(2, 0, s_tx[s_tx_head], PFU_REPORT_LEN)) break;
        s_tx_head = (uint8_t)((s_tx_head + 1u) % PFU_MAX_REPLIES); /* unsigned: no __divsi3 */
        s_tx_count--;
    }
}

#ifdef IKAROSU_TIDE
/* Sends one queued key event when the vendor channel is idle (no reply waiting, no handoff). USB task only. */
void tide_flush_events(void) {
    if (s_tx_count || s_handoff_pending || !tud_mounted() || !tud_hid_n_ready(2)) return;
    uint8_t report[PFU_REPORT_LEN];
    int got;
    ikarosu_tide_sync();
    vTaskSuspendAll(); /* the keyboard task queues events; ChaCha20 runs here, so not a critical section */
    got = ikarosu_tide_next_event(report, tide_now());
    xTaskResumeAll();
    if (got) tud_hid_n_report(2, 0, report, PFU_REPORT_LEN);
}
#endif

static void vendor_request(const uint8_t *buf, uint16_t len) {
    if (s_tx_count || s_handoff_pending) return; /* the tool waits for each reply */
    uint8_t replies[PFU_MAX_REPLIES * PFU_REPORT_LEN];
#ifdef IKAROSU_TIDE
    if (len >= 5) {
        int tide;
        vTaskSuspendAll(); /* keeps the keyboard task out; the HMACs take a few ms, so interrupts stay on */
        tide = ikarosu_tide_handle(buf, len, s_tx[0], tide_now());
        xTaskResumeAll();
        if (tide) {
            s_tx_head = 0; /* bada-tide v2, 0xF1 (docs/tide.md): paired sessions; only pairing keys are stored */
            s_tx_count = 1;
            vendor_flush();
            return;
        }
    }
#endif
#ifdef IKAROSU_TIDE
    taskENTER_CRITICAL(); /* backstop: someone else uses the channel (keymap tool, CLI): end any lease */
    ikarosu_tide_other_command(tide_now());
    taskEXIT_CRITICAL();
#endif
    pfu_action_t action;
    int n = pfu_handle_report(&s_identity, dip_switch_read(), buf, len, replies, &action);
    for (int i = 0; i < n; i++) memcpy(s_tx[i], replies + i * PFU_REPORT_LEN, PFU_REPORT_LEN);
    s_tx_head = 0;
    s_tx_count = (uint8_t)n;
    if (action == PFU_ACTION_ENTER_UPDATER) {
        s_handoff_pending = true;
        s_handoff_at = xTaskGetTickCount() + pdMS_TO_TICKS(50); /* let the E0 ack reach the host */
    }
    vendor_flush();
}

/* E0 needs the presence chord (docs/presence.md): a refused E0 waits for it, and the request sent again within
 * 10 s of the chord is accepted. Recovery and main alike: SW6 stays the way back without keys. */
#include "ikarosu_presence.h"
extern int ikarosu_presence_request(presence_kind_t kind, uint32_t tag);
int pfu_e0_allowed(void) { return ikarosu_presence_request(PRESENCE_E0, 0); }

/* Data EEPROM word program, as the stock firmware does it (HAL-style, PELOCK unlock). */
static void eeprom_write_word(uint32_t addr, uint32_t value) {
    if (FLASH->PECR & FLASH_PECR_PELOCK) {
        FLASH->PEKEYR = 0x89ABCDEFU;
        FLASH->PEKEYR = 0x02030405U;
    }
    while (FLASH->SR & FLASH_SR_BSY) {}
    *(volatile uint32_t *)addr = value;
    while (FLASH->SR & FLASH_SR_BSY) {}
    FLASH->PECR |= FLASH_PECR_PELOCK;
}

/*
 * E0 handoff, copied from the stock A2.49 handler (0x0801ace6): clear the Bank 2 boot flag and
 * its companion word, set the update-request word, then reset. Bank 1 starts in updater mode
 * and the official tool continues with E1-E3. Bank 2 is not erased: if Bank 1 ignored the flags
 * it would simply boot this image again.
 */
static void enter_stock_updater(void) {
    taskDISABLE_INTERRUPTS();
    eeprom_write_word(0x08080360U, 0x00000000U);
    eeprom_write_word(0x08080370U, 0x00000000U);
    eeprom_write_word(0x08081350U, 0x00000001U);
    NVIC_SystemReset();
}

void ikarosu_usb_task(void) {
    vendor_flush();
    if (s_handoff_pending && !s_tx_count && (int32_t)(xTaskGetTickCount() - s_handoff_at) >= 0)
        enter_stock_updater();
}

/* ---- TinyUSB callbacks ------------------------------------------------------------------- */

void tud_mount_cb(void) {
    extern void USB_HID_ResyncKeyboard(void);
    usb_mounted = true;
    led_resume();
    rgb_resume();
    USB_HID_ResyncKeyboard();
}

void tud_umount_cb(void) { usb_mounted = false; }

/* Whether the host armed remote wakeup for the current suspend (dmk upstream 70b61f74, in the pinned tree): a
 * keypress then wakes the host, and the sensors stay powered while suspended so that keypress is seen. */
static volatile bool s_remote_wakeup_en;
bool usb_remote_wakeup_enabled(void) { return s_remote_wakeup_en; }

void tud_suspend_cb(bool remote_wakeup_en) {
    s_remote_wakeup_en = remote_wakeup_en;
    led_suspend();
    rgb_suspend();
}

void tud_resume_cb(void) {
    extern void USB_HID_ResyncKeyboard(void);
    s_remote_wakeup_en = false;
    led_resume();
    rgb_resume();
    USB_HID_ResyncKeyboard();
    extern void keyboard_usb_resume_cb(void);
    keyboard_usb_resume_cb(); /* dmk: wakes the matrix task (ec/matrix.c), as dmk's own tud_resume_cb does */
}

#ifdef VIAL
/* Vial/VIA requests are answered on the same interface; dmk's vial.c does the work. dmk's USB task calls
 * vial_flush_pending_report() too (app_usb_tinyusb.c). */
#include "vial.h"
static uint8_t s_vial_pending[32];
static volatile bool s_vial_has_pending;
void vial_flush_pending_report(void) {
    if (s_vial_has_pending && tud_hid_n_ready(VIAL_ITF) && tud_hid_n_report(VIAL_ITF, 0, s_vial_pending, 32))
        s_vial_has_pending = false;
#ifdef IKAROSU_TIDE
    extern void tide_flush_events(void);
    tide_flush_events(); /* dmk's USB task calls this function in its loop */
#endif
}
#endif

void tud_hid_boot_mode_cb(uint8_t instance, bool boot_mode) {
    (void)instance;
    (void)boot_mode;
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type, uint8_t *buffer,
                               uint16_t reqlen) {
    (void)instance;
    (void)report_id;
    (void)report_type;
    (void)buffer;
    (void)reqlen;
    return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type, uint8_t const *buffer,
                           uint16_t bufsize) {
    (void)report_id;
    if (instance == 2) {
        vendor_request(buffer, bufsize);
    }
#ifdef VIAL
    else if (instance == VIAL_ITF && bufsize >= 32) {
        uint8_t response[32];
        vial_process_packet(buffer, response);
        memcpy(s_vial_pending, response, 32);
        s_vial_has_pending = true;
        vial_flush_pending_report();
    }
#endif
    else if (instance == 0 && report_type == HID_REPORT_TYPE_OUTPUT && bufsize >= 1) {
        led_set_hid_state(buffer[0]);
    }
}

void tud_hid_report_complete_cb(uint8_t instance, uint8_t const *report, uint16_t len) {
    (void)report;
    (void)len;
    if (instance == 2) vendor_flush();
#ifdef VIAL
    if (instance == VIAL_ITF) vial_flush_pending_report();
#endif
}

/* dmk's HHKB modules log through the debug console, which the recovery image doesn't expose. */
void debug_console_write(const char *buf, size_t len) {
    (void)buf;
    (void)len;
}
void debug_console_printf(const char *fmt, ...) { (void)fmt; }
void debug_console_flush(void) {}

/* Built with -nostartfiles (scripts/build.sh): dmk's startup still calls __libc_init_array, and the only
 * constructor crt would have registered is its own frame_dummy. No C++, no constructors. */
void __libc_init_array(void) {}
