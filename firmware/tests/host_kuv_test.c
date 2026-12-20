/*
 * Host tests for the keys, USB and Vial modules (firmware/keys, usb, vial). Compiled twice by tests/test_kuv.py,
 * once per variant (-DIKAROSU_VARIANT_MAIN / _RECOVERY), with -DKUV_HOST -DPLATFORM_HOST_MODEL.
 *
 * Every test runs in a forked child, so it starts from the modules' power-on state (static data as loaded).
 * Models: the data EEPROM and FLASH registers (PELOCK keys, write-1-to-clear SR, injected write errors, a write
 * log), the report queue, the HID endpoints, the PFU endpoint, the clock.
 * `dump <dir>` writes binary blobs (translation tables, descriptors, default keymaps) for the Python side's hashes.
 *
 * SPDX-License-Identifier: MIT
 */
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "cm0plus.h"
#include "eeprom_word.h"
#include "hid_class.h"
#include "indicators.h"
#include "keymap.h"
#include "keys.h"
#include "kuv_os.h"
#include "output.h"
#include "pfu_channel.h"
#include "ikarosu_unit.h"
#include "pfu_proto.h"
#include "platform.h"
#include "presence.h"
#include "report_pipeline.h"
#include "stm32l072_regs.h"
#include "usb_descriptors.h"
#include "usb_state.h"

#if !defined(IKAROSU_VARIANT_RECOVERY)
#include "ikarosu_tide.h"
#include "keymap_store.h"
#include "vial.h"
#include "vial_translate.h"
#define MAIN 1
#else
#define MAIN 0
#endif

#if MAIN
#define HID_QUEUE_DEPTH 12u
#else
#define HID_QUEUE_DEPTH 16u
#endif

/* ================================================================================================== */
/* harness                                                                                            */
/* ================================================================================================== */

static int g_fail;
#define CHECK(cond, ...)                                                                                     \
    do {                                                                                                     \
        if (!(cond)) {                                                                                       \
            g_fail++;                                                                                        \
            printf("  FAIL  %s:%d: ", __FILE__, __LINE__);                                                   \
            printf(__VA_ARGS__);                                                                             \
            printf("\n");                                                                                    \
        }                                                                                                    \
    } while (0)

static uint32_t g_now = 1;
uint32_t kuv_host_now(void) { return g_now; }

/* ---- resets: platform_reset / platform_reboot / keys and Vial reset hooks longjmp out ---------------- */
static jmp_buf g_reset_jmp;
static int g_reset_armed, g_resets, g_reboots;
static uint32_t g_primask;
void cpu_irq_disable(void) { g_primask = 1; }
void cpu_irq_enable(void) { g_primask = 0; }
uint32_t cpu_primask_get(void) { return g_primask; }
void cpu_primask_set(uint32_t v) { g_primask = v; }
void cpu_system_reset(void)
{
    g_resets++;
    if (g_reset_armed) {
        longjmp(g_reset_jmp, 1);
    }
    printf("  FAIL  unexpected reset\n");
    exit(2);
}
void platform_reset(void) { cpu_system_reset(); }
void platform_reboot(void)
{
    g_reboots++;
    cpu_system_reset();
}
void keys_hook_reset(void) { platform_reboot(); }
#if MAIN
void vial_hook_reset(void) { platform_reboot(); }
#endif

/* ---- FLASH / EEPROM model ---------------------------------------------------------------------------- */
static flash_regs_t g_flash;
static uint32_t g_ee[DATA_EEPROM_SIZE / 4], g_ee_shadow[DATA_EEPROM_SIZE / 4];
static uint32_t g_pekeyr_shadow, g_sr_shadow;
static int g_key_state;
typedef struct {
    uint32_t addr, value;
    int unlocked, irq_masked;
} ee_write_t;
static ee_write_t g_log[4096];
static int g_nlog;
static uint32_t g_fail_addr; /* a write here fails (WRPERR, word unchanged) */
static int g_fail_count;
static int g_prog_touched;   /* PRGKEYR, PROG or ERASE ever used (program memory: must never happen) */
static uint8_t g_scratch[4096];

static void flash_model_update(void)
{
    if (g_flash.PEKEYR != g_pekeyr_shadow) { /* PEKEYR written since the last access */
        uint32_t k = g_flash.PEKEYR;
        g_pekeyr_shadow = k;
        if (k == FLASH_PEKEY1) {
            g_key_state = 1;
        } else if (k == FLASH_PEKEY2 && g_key_state == 1) {
            g_flash.PECR &= ~FLASH_PECR_PELOCK;
            g_key_state = 0;
        } else {
            g_key_state = 0;
        }
    }
    if (g_flash.SR != g_sr_shadow) { /* CPU wrote SR: write 1 to clear */
        g_flash.SR = g_sr_shadow & ~g_flash.SR;
        g_sr_shadow = g_flash.SR;
    }
    if (g_flash.PRGKEYR || (g_flash.PECR & (FLASH_PECR_PROG | FLASH_PECR_ERASE))) {
        g_prog_touched = 1;
    }
    for (unsigned i = 0; i < DATA_EEPROM_SIZE / 4; i++) {
        if (g_ee[i] == g_ee_shadow[i]) {
            continue;
        }
        uint32_t addr = DATA_EEPROM_BASE + 4u * i;
        int unlocked = !(g_flash.PECR & FLASH_PECR_PELOCK);
        if (g_nlog < 4096) {
            g_log[g_nlog++] = (ee_write_t){addr, g_ee[i], unlocked, (int)g_primask};
        }
        if (!unlocked || (g_fail_addr == addr && g_fail_count > 0)) { /* a locked or failing write */
            if (g_fail_addr == addr) {
                g_fail_count--;
            }
            g_ee[i] = g_ee_shadow[i];
            g_flash.SR |= FLASH_SR_WRPERR;
            g_sr_shadow = g_flash.SR;
            continue;
        }
        g_ee_shadow[i] = g_ee[i];
    }
}

void host_model_step(void) {}

void *host_mem(uintptr_t addr)
{
    if (addr == FLASH_R_BASE) {
        flash_model_update();
        return &g_flash;
    }
    if (addr >= DATA_EEPROM_BASE && addr < DATA_EEPROM_BASE + DATA_EEPROM_SIZE) {
        return (uint8_t *)g_ee + (addr - DATA_EEPROM_BASE);
    }
    return g_scratch;
}

static void ee_init(void)
{
    memset(g_ee, 0, sizeof g_ee);
    memset(&g_flash, 0, sizeof g_flash);
    g_flash.PECR = FLASH_PECR_PELOCK | FLASH_PECR_PRGLOCK;
    memcpy(g_ee_shadow, g_ee, sizeof g_ee);
    g_pekeyr_shadow = 0;
    g_sr_shadow = 0;
    g_nlog = 0;
}
static void ee_poke(uint32_t addr, uint32_t v) /* set EEPROM content without logging */
{
    g_ee[(addr - DATA_EEPROM_BASE) / 4] = v;
    g_ee_shadow[(addr - DATA_EEPROM_BASE) / 4] = v;
}
__attribute__((unused)) static uint32_t ee_peek(uint32_t addr) { return g_ee[(addr - DATA_EEPROM_BASE) / 4]; }

/* ---- USB state, endpoints, queue -------------------------------------------------------------------- */
static bool g_mounted = true, g_suspended, g_rw_armed;
bool usb_state_mounted(void) { return g_mounted; }
bool usb_state_suspended(void) { return g_suspended; }
bool usb_state_remote_wakeup_armed(void) { return g_rw_armed; }
bool usb_power_saving_applies(void) { return false; }
bool usb_power_saving_leds_off(void) { return false; }

static uint8_t g_protocol0 = HID_PROTOCOL_REPORT_MODE;
static bool g_ep_ready[ITF_COUNT] = {true, true, true, true};
static bool g_auto_ready = true; /* endpoints free again at once */
typedef struct {
    uint8_t itf, len, data[64];
} sent_t;
static sent_t g_sent[512];
static int g_nsent;
bool hidc_ready(uint8_t itf) { return itf < ITF_COUNT && g_ep_ready[itf]; }
bool hidc_send(uint8_t itf, const void *buf, uint16_t len)
{
    if (!hidc_ready(itf) || g_nsent >= 512) {
        return false;
    }
    g_sent[g_nsent].itf = itf;
    g_sent[g_nsent].len = (uint8_t)len;
    memcpy(g_sent[g_nsent].data, buf, len);
    g_nsent++;
    if (!g_auto_ready) {
        g_ep_ready[itf] = false; /* busy until the host polls */
    }
    return true;
}
uint8_t hidc_protocol(uint8_t itf) { return itf == 0 ? g_protocol0 : HID_PROTOCOL_REPORT_MODE; }
void hidc_out_resume(uint8_t itf) { (void)itf; }

/* PFU endpoint: the same model through the class driver's interface 2 */
/* DIP state (bit i = SW(i+1) ON). Default SW5 ON only: SW1 ON would bypass the presence chord (dip.md), which
 * the chord tests must not see; test_sw1_bypass flips it. */
static uint8_t g_dip = 0x10;
uint8_t pfu_hook_dip(void) { return g_dip; }
int presence_bypass_switch(void) { return g_dip & 1u; } /* key_task.c reads PA3 at each request */

/* The scan's side of 0xF0 (scan/scan_diag.c; its own tests are in host_scan_test.c): fakes that show the routing. */
static int g_diag_resets;
uint16_t scan_diag_value(unsigned kind, unsigned index) { return (uint16_t)(kind * 1000u + index); }
void scan_diag_request_reset(void) { g_diag_resets++; }
void scan_diag_timing(uint8_t out[22])
{
    for (unsigned i = 0; i < 22; i++) {
        out[i] = (uint8_t)(0xA0 + i);
    }
}
/* The hybrid module's side of 0xF0 (hybrid/radio_record.c; its own tests are in host_hybrid_test.c). */
static int g_radio_clears;
void hyb_diag_radio_record(uint8_t out[56])
{
    for (unsigned i = 0; i < 56; i++) {
        out[i] = (uint8_t)(0x40 + i);
    }
}
void hyb_diag_radio_clear(void) { g_radio_clears++; }
void rtos_stack_marks(uint8_t out[10])
{
    for (unsigned i = 0; i < 10u; i++) {
        out[i] = (uint8_t)(0x70u + i);
    }
}
void hyb_diag_request_log(uint8_t out[58])
{
    for (unsigned i = 0; i < 58; i++) {
        out[i] = (uint8_t)(0x80 + i);
    }
}
bool pfu_hook_ep_ready(void) { return g_mounted && hidc_ready(ITF_VENDOR); }
bool pfu_hook_send(const uint8_t report[64]) { return hidc_send(ITF_VENDOR, report, 64); }

static rp_item_t g_q[256];
static unsigned g_q_head, g_q_count, g_q_cap = 256;
static rp_item_t g_qlog[1024]; /* every entry ever queued, in order */
static int g_nqlog;
bool rp_queue_send(const rp_item_t *item, uint32_t wait_ms)
{
    if (g_q_count >= g_q_cap) {
        g_now += wait_ms; /* the producer waited */
        return false;
    }
    g_q[(g_q_head + g_q_count) % 256] = *item;
    g_q_count++;
    if (g_nqlog < 1024) {
        g_qlog[g_nqlog++] = *item;
    }
    return true;
}
bool rp_queue_peek(rp_item_t *item)
{
    if (!g_q_count) {
        return false;
    }
    *item = g_q[g_q_head];
    return true;
}
void rp_queue_pop(void)
{
    if (g_q_count) {
        g_q_head = (g_q_head + 1) % 256;
        g_q_count--;
    }
}
void rp_queue_reset(void) { g_q_head = g_q_count = 0; }
bool rp_queue_empty(void) { return g_q_count == 0; }
void rp_notify_usb_task(void) {}

/* ---- output (hybrid seam): strong versions so the tests can switch them ------------------------------ */
static bool g_bt, g_batt;
static int g_toggles, g_bt_keys[32], g_nbt;
bool output_is_bluetooth(void) { return g_bt; }
bool output_on_battery(void) { return g_batt; }
void output_toggle(void) { g_toggles++; }
void output_bluetooth_key(uint16_t code)
{
    if (g_nbt < 32) {
        g_bt_keys[g_nbt++] = code;
    }
}

/* ---- key engine glue ---------------------------------------------------------------------------------- */
void keys_hook_presence(int k, bool pressed, uint32_t now) { presence_key(k, pressed, now); }
#if MAIN
static uint16_t g_sent_usage[256];
static int g_nsent_usage;
void keys_hook_key_sent(uint16_t usage, bool pressed, uint32_t now)
{
    if (g_nsent_usage < 256) {
        g_sent_usage[g_nsent_usage++] = (uint16_t)(usage | (pressed ? 0 : 0x4000));
    }
    tide_key_sent(usage, pressed, keys_mods(), now);
}
void keys_hook_tide_sync(void) { tide_sync(); }
#else
void keys_hook_key_sent(uint16_t usage, bool pressed, uint32_t now)
{
    (void)usage;
    (void)pressed;
    (void)now;
}
void keys_hook_tide_sync(void) {}
#endif
int presence_request_now(presence_kind_t kind, uint32_t tag) { return presence_request(kind, tag, g_now); }
uint32_t presence_held_ms_now(void) { return presence_held_ms(g_now); }
int presence_led_state_now(void) { return presence_led_state(g_now); }
void presence_poll_now(void) { presence_poll(g_now); }

#if MAIN
static uint8_t g_rnd;
int ikarosu_random(uint8_t *out, unsigned n)
{
    while (n--) {
        *out++ = g_rnd++;
    }
    return 1;
}
#endif

/* ---- helpers ---------------------------------------------------------------------------------------- */

static void hex(char *out, const uint8_t *b, unsigned n)
{
    out[0] = 0;
    for (unsigned i = 0; i < n; i++) {
        sprintf(out + strlen(out), i ? " %02X" : "%02X", b[i]);
    }
}

/* parse "02 00 23" into bytes, zero padded to n */
static void unhex(const char *s, uint8_t *b, unsigned n)
{
    memset(b, 0, n);
    for (unsigned i = 0; i < n && *s;) {
        while (*s == ' ') {
            s++;
        }
        if (!*s) {
            break;
        }
        b[i++] = (uint8_t)strtoul(s, (char **)&s, 16);
    }
}

/* key matrix */
static uint16_t g_rows[5];
static const uint8_t KPOS[69][2] = {
    {4, 0}, {4, 3}, {4, 2}, {4, 4}, {4, 5}, {4, 6}, {4, 7}, {4, 11}, {4, 8}, {4, 9}, {4, 10}, {4, 12}, {4, 14},
    {4, 13}, {2, 13}, {2, 0}, {2, 3}, {2, 2}, {2, 4}, {2, 5}, {2, 6}, {2, 7}, {2, 11}, {2, 8}, {2, 9}, {2, 10},
    {2, 12}, {2, 14}, {0, 13}, {0, 0}, {0, 3}, {0, 2}, {0, 4}, {0, 5}, {0, 6}, {0, 7}, {0, 11}, {0, 8}, {0, 9},
    {0, 10}, {0, 12}, {0, 14}, {3, 0}, {3, 3}, {3, 2}, {3, 4}, {3, 5}, {3, 6}, {3, 7}, {3, 11}, {3, 8}, {3, 9},
    {3, 10}, {3, 12}, {3, 14}, {3, 13}, {4, 1}, {1, 1}, {1, 3}, {0, 1}, {3, 1}, {1, 6}, {1, 11}, {1, 8}, {1, 9},
    {1, 10}, {1, 12}, {1, 14}, {1, 13}};

/* One scan pass: keys (key index, +1 press / -1 release encoded as k or ~k), rows published ascending, first
 * flag on the first changed row; then the queue drains (round end). */
static void scan(int n, ...)
{
    uint16_t nr[5];
    memcpy(nr, g_rows, sizeof nr);
    va_list ap;
    va_start(ap, n);
    for (int i = 0; i < n; i++) {
        int v = va_arg(ap, int);
        int k = v >= 0 ? v : ~v;
        uint16_t bit = (uint16_t)(1u << KPOS[k][1]);
        if (v >= 0) {
            nr[KPOS[k][0]] |= bit;
        } else {
            nr[KPOS[k][0]] &= (uint16_t)~bit;
        }
    }
    va_end(ap);
    presence_poll(g_now); /* the key task refreshes (and polls the chord) at the start of every loop */
    bool first = true;
    for (unsigned r = 0; r < 5; r++) {
        if (nr[r] != g_rows[r]) {
            keys_row(r, nr[r], first, g_now);
            first = false;
            g_rows[r] = nr[r];
        }
    }
    keys_round_end();
}
#define DOWN(k) (k)
#define UP(k) (~(k))
static void tap(int k)
{
    scan(1, DOWN(k));
    scan(1, UP(k));
}

/* the produced state changes, as the boot form "mm 00 s1..s6" or "C uuu" for consumer entries */
static int g_qseen;
static void take(char *out)
{
    out[0] = 0;
    if (g_qseen >= g_nqlog) {
        strcpy(out, "(none)");
        return;
    }
    rp_item_t *it = &g_qlog[g_qseen++];
    if (it->kind == RP_KIND_KEYBOARD) {
        kb_report_t r;
        memcpy(&r, it->data, sizeof r);
        uint8_t b[8] = {r.mods, 0};
        memcpy(b + 2, r.slots, 6);
        hex(out, b, 8);
    } else {
        sprintf(out, "C %03X", it->data[0] | it->data[1] << 8);
    }
}
static kb_report_t last_kb(void)
{
    kb_report_t r;
    memset(&r, 0, sizeof r);
    for (int i = g_qseen - 1; i >= 0; i--) {
        if (g_qlog[i].kind == RP_KIND_KEYBOARD) {
            memcpy(&r, g_qlog[i].data, sizeof r);
            break;
        }
    }
    return r;
}
static bool bits_are(const kb_report_t *r, const char *usages) /* set usages (mods as E0-E7) == list */
{
    uint8_t want[32] = {0}, got[32] = {0};
    uint8_t list[40];
    unhex(usages, list, 40);
    for (int i = 0; i < 40 && list[i]; i++) {
        want[list[i] >> 3] |= (uint8_t)(1u << (list[i] & 7));
    }
    memcpy(got, r->bitmap, 29);
    got[28] |= r->mods;
    return memcmp(want, got, 29) == 0;
}

/* expect the next produced changes, in order; then no more */
static void expect_seq(const char *name, int n, ...)
{
    va_list ap;
    va_start(ap, n);
    for (int i = 0; i < n; i++) {
        const char *want = va_arg(ap, const char *);
        char got[64];
        take(got);
        if (want[0] == 'C') {
            CHECK(!strcmp(got, want), "%s: change %d: got %s want %s", name, i + 1, got, want);
        } else {
            uint8_t wb[8];
            char ws[64];
            unhex(want, wb, 8);
            hex(ws, wb, 8);
            CHECK(!strcmp(got, ws), "%s: change %d: got %s want %s", name, i + 1, got, ws);
        }
    }
    va_end(ap);
    char rest[64];
    if (g_qseen < g_nqlog) {
        take(rest);
        CHECK(0, "%s: unexpected extra change %s", name, rest);
        g_qseen = g_nqlog;
    }
}
static void expect_none(const char *name) { expect_seq(name, 0); }

/* ================================================================================================== */
/* keys.md 13: K-vectors                                                                               */
/* ================================================================================================== */

static void setup_keys(void)
{
    memset(g_rows, 0, sizeof g_rows);
    ee_init();
#if MAIN
    keymap_store_load(); /* defaults (EEPROM blank) */
#endif
    keys_init();
    report_state_clear();
}

#if MAIN
/* set key index k on layer l to a VIA keycode, as Vial would (through the translation) */
static void vial_set(unsigned l, unsigned k, uint16_t via) { keymap_set(l, k, via_to_stored(via)); }
#endif

static void test_k_vectors(void)
{
    setup_keys();
    enum { A = 30, S = 31, D = 32, F = 33, G = 34, H = 35, J = 36, K = 37, Z = 43, X = 44, LSHIFT = 42,
           LCTRL = 29, FN = 56, FN2 = 65, ESC = 0, Q = 16 };

    tap(A);
    expect_seq("K1", 2, "00 00 04", "00");

    scan(1, DOWN(A)); scan(1, DOWN(S)); scan(1, DOWN(D)); scan(1, DOWN(F)); scan(1, DOWN(G)); scan(1, DOWN(Z));
    expect_seq("K2 fill", 6, "00 00 04", "00 00 04 16", "00 00 04 16 07", "00 00 04 16 07 09",
               "00 00 04 16 07 09 0A", "00 00 04 16 07 09 0A 1D");
    scan(1, DOWN(X));
    expect_seq("K2 7th", 1, "00 00 16 07 09 0A 1D 1B");
    kb_report_t r = last_kb();
    CHECK(bits_are(&r, "04 07 09 0A 16 1B 1D"), "K2: 7th key: evicted A stays in the bitmap");
    scan(1, UP(A));
    expect_seq("K2 release evicted", 1, "00 00 16 07 09 0A 1D 1B");
    r = last_kb();
    CHECK(bits_are(&r, "07 09 0A 16 1B 1D"), "K2: release of the evicted key clears its bit only");
    scan(1, UP(X));
    expect_seq("K2 release X", 1, "00 00 16 07 09 0A 1D");
    scan(1, UP(S)); scan(1, UP(D)); scan(1, UP(F)); scan(1, UP(G)); scan(1, UP(Z));
    expect_seq("K2 close up", 5, "00 00 07 09 0A 1D", "00 00 09 0A 1D", "00 00 0A 1D", "00 00 1D", "00");

    scan(3, DOWN(A), DOWN(S), DOWN(D));
    expect_seq("K3 one scan", 1, "00 00 16 04 07");
    scan(3, UP(A), UP(S), UP(D));
    expect_seq("K3 release", 1, "00");

    scan(2, DOWN(LSHIFT), DOWN(A));
    expect_seq("K4", 2, "00 00 04", "02 00 04");
    r = last_kb();
    CHECK(bits_are(&r, "04 E1"), "K4: bitmap {04, E1}");
    scan(2, UP(LSHIFT), UP(A));
    expect_seq("K4 release", 2, "02 00 00", "00");

    scan(1, DOWN(FN)); scan(1, DOWN(ESC)); scan(1, UP(FN)); scan(1, UP(ESC));
    expect_seq("K5", 2, "00 00 66", "00");

    scan(1, DOWN(FN)); tap(A); tap(D); scan(1, UP(FN));
    expect_seq("K6", 4, "C 0EA", "C 000", "C 0E2", "C 000");

    scan(1, DOWN(FN)); scan(1, DOWN(FN2)); scan(1, UP(FN));
    CHECK(keys_layer_state() == 0x3, "K7: {0,1} held by the right Fn");
    scan(1, DOWN(ESC)); scan(1, UP(FN2));
    CHECK(keys_layer_state() == 0x1, "K7: {0} at the second Fn's release");
    scan(1, UP(ESC));
    expect_seq("K7", 2, "00 00 66", "00");

#if MAIN
    scan(1, DOWN(FN));
    CHECK(keys_layer_state() == 0x3, "K8: {0,1}");
    scan(1, DOWN(LCTRL));
    CHECK(keys_layer_state() == 0x7, "K8: {0,1,2}");
    tap(1);
    tap(10);
    scan(1, UP(LCTRL));
    CHECK(keys_layer_state() == 0x3, "K8: back to {0,1}");
    scan(1, UP(FN));
    CHECK(keys_layer_state() == 0x1, "K8: {0}");
    CHECK(g_nbt == 1 && g_bt_keys[0] == 0x7E02, "K8: Bluetooth action 0x7E02 (got %d actions)", g_nbt);
    CHECK(g_toggles == 0, "K8: Output USB with USB output: nothing");
    expect_none("K8");
    g_bt = true;
    scan(1, DOWN(FN)); scan(1, DOWN(LCTRL)); tap(10); scan(1, UP(LCTRL)); scan(1, UP(FN));
    CHECK(g_toggles == 1, "0x7E11: Bluetooth output on USB power: toggles back to USB");
    g_batt = true;
    scan(1, DOWN(FN)); scan(1, DOWN(LCTRL)); tap(10); scan(1, UP(LCTRL)); scan(1, UP(FN));
    CHECK(g_toggles == 2, "0x7E11: Bluetooth output on battery: back to USB too (hybrid.md 4, 2026-12-01)");
    g_bt = g_batt = false;
    g_qseen = g_nqlog;

    g_nbt = 0;
    scan(1, DOWN(FN)); tap(Q); scan(1, UP(FN));
    CHECK(g_nbt == 1 && g_bt_keys[0] == 0x7E0D, "K9: Fn+Q: Bluetooth action 0x7E0D");
    expect_none("K9");

    /* K10 */
    scan(1, DOWN(FN)); scan(1, DOWN(55)); scan(1, UP(55)); scan(1, UP(FN));
    CHECK(keys_layer_state() == 0x9 && ansi_on(), "K10: ANSI on: {0,3} after Fn up");
    expect_none("K10 enter");
    scan(1, DOWN(12));
    expect_seq("K10 ^ down", 2, "02 00 00", "02 00 23");
    r = last_kb();
    CHECK(bits_are(&r, "23 E1"), "K10 ^: {23, E1}");
    scan(1, UP(12));
    expect_seq("K10 ^ up", 2, "02 00 00", "00");
    tap(26);
    expect_seq("K10 @", 4, "02 00 00", "02 00 1F", "02 00 00", "00");
    scan(1, DOWN(LSHIFT));
    expect_seq("K10 LShift", 1, "02 00 00");
    tap(2);
    expect_seq("K10 #2 (kept)", 2, "02 00 34", "02 00 00");
    tap(7);
    expect_seq("K10 #7 (lifted)", 4, "00", "00 00 34", "00", "02 00 00");
    tap(10);
    expect_none("K10 #10 (nothing)");
    scan(1, UP(LSHIFT));
    expect_seq("K10 LShift up", 1, "00");
    scan(1, DOWN(ESC));
    CHECK(keys_layer_state() == 0x1 && !ansi_on(), "K10: Esc leaves ANSI mode");
    scan(1, UP(ESC));
    expect_seq("K10 Esc", 2, "00 00 29", "00");

    /* K11 */
    scan(1, DOWN(FN)); scan(1, DOWN(55)); scan(1, UP(55)); scan(1, UP(FN));
    scan(1, DOWN(LSHIFT)); scan(1, DOWN(7)); scan(1, DOWN(A)); scan(1, UP(7)); scan(1, UP(A)); scan(1, UP(LSHIFT));
    /* 1.1.3, deliberate difference from keys.md 7.4 and the vector (main): the press of A ends ' (its key, then
     * the Shift shown again), so A goes out shifted; the release of the ended #7 does nothing */
    expect_seq("K11", 8, "02", "00", "00 00 34", "00", "02 00 00", "02 00 04", "02 00 00", "00");

    /* K12 (still in ANSI mode) */
    scan(1, DOWN(12)); scan(1, DOWN(A)); scan(1, UP(12)); scan(1, UP(A));
    /* 1.1.2, deliberate difference from keys.md 7.4: the press of A ends ^ (its key, then its Shift) */
    expect_seq("K12", 6, "02 00 00", "02 00 23", "02 00 00", "00", "00 00 04", "00");
    /* @ then 2 (the same usage): @ ends, 2 is a new press */
    scan(1, DOWN(26)); scan(1, DOWN(2)); scan(1, UP(26)); scan(1, UP(2));
    expect_seq("K12 @ then 2", 6, "02 00 00", "02 00 1F", "02 00 00", "00", "00 00 1F", "00");
    /* 2 then @: Shift, a state without the usage, then the usage again */
    scan(1, DOWN(2)); scan(1, DOWN(26)); scan(1, UP(2)); scan(1, UP(26));
    expect_seq("K12 2 then @", 6, "00 00 1F", "02 00 1F", "02 00 00", "02 00 1F", "02 00 00", "00");
    /* LShift: 2 (" = Shift+34) then 7 (' = 34 with Shift lifted); 1.1.3: the press of 7 ends " first */
    scan(1, DOWN(LSHIFT)); scan(1, DOWN(2)); scan(1, DOWN(7)); scan(1, UP(2)); scan(1, UP(7)); scan(1, UP(LSHIFT));
    expect_seq("K12 \" then '", 8, "02 00 00", "02 00 34", "02 00 00", "00", "00 00 34", "00", "02 00 00", "00");
    /* ^, A, @: the release of the ended ^ does not take @'s Shift */
    scan(1, DOWN(12)); scan(1, DOWN(A)); scan(1, DOWN(26)); scan(1, UP(12)); scan(1, UP(26)); scan(1, UP(A));
    expect_seq("K12 ^ A @", 10, "02 00 00", "02 00 23", "02 00 00", "00", "00 00 04", "02 00 04", "02 00 04 1F",
               "02 00 04", "00 00 04", "00");
    tap(ESC);
    g_qseen = g_nqlog;

    /* ANSI deliberate difference: 0x7E12 while on does nothing (one exit always leaves) */
    vial_set(0, G, 0x7E12);
    tap(G);
    tap(G);
    CHECK(keys_layer_state() == 0x9, "ANSI key twice: layer 3 once");
    tap(ESC);
    CHECK(keys_layer_state() == 0x1, "one exit key leaves ANSI mode");
    g_qseen = g_nqlog;

    /* K13: stored codes with no handler do nothing */
    static const uint16_t NOTHING[] = {0x4104, 0x2204, 0x3204, 0x5281, 0x52A2, 0x7E00, 0x7E01, 0x7E13,
                                       0x7700, 0x00CD, 0x7820, 0x7100, 0x00A5};
    for (unsigned i = 0; i < sizeof NOTHING / sizeof NOTHING[0]; i++) {
        vial_set(0, G, NOTHING[i]);
        tap(G);
        char nm[32];
        sprintf(nm, "K13 %04X", NOTHING[i]);
        expect_none(nm);
    }
    CHECK(via_to_stored(0x4104) == 0x84000104u && via_to_stored(0x2204) == 0x88000204u &&
              via_to_stored(0x3204) == 0x88002004u && via_to_stored(0x5281) == 0x02020001u &&
              via_to_stored(0x52A2) == 0x02010200u && via_to_stored(0x7700) == 0xC0u &&
              via_to_stored(0x00CD) == 0xF0u,
          "K13 stored forms");
    vial_set(0, G, 0x00A8); tap(G); expect_seq("K13 00A8", 2, "C 0E2", "C 000");
    vial_set(0, G, 0x00BD); tap(G); expect_seq("K13 00BD", 2, "C 06F", "C 000");
    vial_set(0, G, 0x00B4); tap(G); expect_seq("K13 00B4", 2, "C 221", "C 000");
    vial_set(0, G, 0x0204); tap(G); expect_seq("K13 0204", 4, "02 00 00", "02 00 04", "02 00 00", "00");
    vial_set(0, G, 0x1204);
    CHECK(keymap_get(0, G) == 0x01002004u, "K13 1204 stored 01002004");
    scan(1, DOWN(G)); expect_seq("K13 1204", 2, "20 00 00", "20 00 04");
    r = last_kb();
    CHECK(bits_are(&r, "04 E5"), "K13 1204: {04, E5}");
    scan(1, UP(G)); g_qseen = g_nqlog;
    vial_set(0, G, 0x0A04);
    scan(1, DOWN(G)); expect_seq("K13 0A04", 2, "0A 00 00", "0A 00 04");
    scan(1, UP(G)); g_qseen = g_nqlog;
    vial_set(0, G, 0x02E0);
    CHECK(keymap_get(0, G) == 0x010002E0u, "K13 02E0 stored 010002E0");
    scan(1, DOWN(G)); expect_seq("K13 02E0", 1, "03 00 00");
    scan(1, UP(G)); expect_seq("K13 02E0 up", 1, "00");
    g_nsent_usage = 0;
    vial_set(0, G, 0x0204); tap(G);
    CHECK(g_nsent_usage == 0, "6.2: modified keys are not announced");
    g_qseen = g_nqlog;
    {
        int jumped = 0;
        vial_set(0, G, 0x7C00);
        g_reset_armed = 1;
        if (!setjmp(g_reset_jmp)) {
            scan(1, DOWN(G));
        } else {
            jumped = 1;
        }
        g_reset_armed = 0;
        CHECK(jumped && g_reboots == 1, "K13 7C00: reset on press");
    }
    setup_keys();
    memset(g_rows, 0, sizeof g_rows);
    g_qseen = g_nqlog;

    /* K14 TG(1) */
    vial_set(0, G, 0x5261);
    tap(G);
    CHECK(keys_layer_state() == 0x3, "K14: {0,1}");
    tap(ESC);
    expect_seq("K14 Esc on 1", 2, "00 00 66", "00");
    tap(G);
    CHECK(keys_layer_state() == 0x1, "K14: {0}");
    tap(ESC);
    expect_seq("K14 Esc on 0", 2, "00 00 29", "00");

    /* K15 TO(2), TO(0) on layer 2's 1 */
    vial_set(0, G, 0x5202);
    vial_set(2, 1, 0x5200);
    tap(G);
    CHECK(keys_layer_state() == 0x4, "K15: {2}");
    tap(A);
    expect_none("K15 A on {2}");
    tap(1);
    CHECK(keys_layer_state() == 0x1, "K15: back to {0}");
    tap(A);
    expect_seq("K15 A", 2, "00 00 04", "00");

    /* K16 DF(2) */
    vial_set(0, G, 0x5242);
    tap(G);
    CHECK(keys_layer_state() == 0x4 && keys_default_layer() == 2, "K16: {2}, default 2");
    tap(A); tap(FN); tap(ESC);
    expect_none("K16 A, Fn, Esc");
    setup_keys();
    memset(g_rows, 0, sizeof g_rows);
    g_qseen = g_nqlog;

    /* K17 KC_NO / KC_TRNS on layer 1 */
    vial_set(1, A, 0x0000);
    CHECK(keymap_get(1, A) == 0x40000000u, "K17: KC_NO stored 40000000");
    scan(1, DOWN(FN)); tap(A); scan(1, UP(FN));
    expect_none("K17 KC_NO");
    vial_set(1, A, 0x0001);
    scan(1, DOWN(FN)); tap(A); scan(1, UP(FN));
    expect_seq("K17 KC_TRNS", 2, "00 00 04", "00");

    /* K18 two keys, one usage */
    vial_set(0, G, 0x0004);
    scan(1, DOWN(A)); scan(1, DOWN(G)); scan(1, UP(A)); scan(1, UP(G));
    expect_seq("K18", 2, "00 00 04", "00");

    /* K19 */
    scan(1, DOWN(A)); scan(1, DOWN(FN)); scan(1, UP(A));
    CHECK(keys_layer_state() == 0x3, "K19: {0,1} until Fn up");
    scan(1, UP(FN));
    expect_seq("K19", 2, "00 00 04", "00");

    /* K20: same usage twice in one scan */
    scan(2, DOWN(A), DOWN(G));
    expect_seq("K20", 1, "00 00 04");
    scan(2, UP(A), UP(G));
    expect_seq("K20 release", 1, "00");
    setup_keys();
    g_qseen = g_nqlog;
#endif

    /* K21 */
    scan(3, DOWN(LCTRL), DOWN(LSHIFT), DOWN(A));
    expect_seq("K21", 3, "01 00 00", "01 00 04", "03 00 04");
    scan(3, UP(LCTRL), UP(LSHIFT), UP(A));
    expect_seq("K21 release", 3, "02 00 04", "02 00 00", "00");

    /* K22 */
    scan(8, DOWN(30), DOWN(31), DOWN(32), DOWN(33), DOWN(34), DOWN(35), DOWN(36), DOWN(37));
    expect_seq("K22", 1, "00 00 07 09 0A 0B 0E 0D");
    r = last_kb();
    CHECK(bits_are(&r, "04 07 09 0A 0B 0D 0E 16"), "K22: all eight in the bitmap");
    scan(8, UP(30), UP(31), UP(32), UP(33), UP(34), UP(35), UP(36), UP(37));
    expect_seq("K22 release", 1, "00");

    /* tasks.md test vector 1: row-event expansion */
    keys_row(2, 0x0005, true, g_now);
    keys_row(0, 0x4000, false, g_now);
    keys_round_end();
    expect_seq("tasks TV1", 1, "00 00 2B 1A 32"); /* (2,0) Tab, (2,2) W, (0,14) ] in one batch */
    keys_row(2, 0x0004, true, g_now);
    keys_round_end();
    expect_seq("tasks TV1 release", 1, "00 00 1A 32");
    keys_row(7, 0x7FFF, true, g_now);
    keys_round_end();
    expect_none("row >= 5 ignored");
}

#if MAIN
/* 1.1.3, deliberate difference from keys.md 7.4 and 9 (main): a key translated with LShift (ansi.c) ends at the
 * press of another key that sends a usage, as a modified key does since 1.1.2, and the Shift it lifted is restored
 * from the physical LShift, never counted twice. */
static void ansi_fresh(void) /* a fresh key state, ANSI mode on, no change pending */
{
    setup_keys();
    scan(1, DOWN(56)); scan(1, DOWN(55)); scan(1, UP(55)); scan(1, UP(56));
    CHECK(ansi_on(), "ANSI shift: mode on");
    g_qseen = g_nqlog;
}

static void test_ansi_shift(void)
{
    enum { A = 30, LSHIFT = 42, ESC = 0, K2 = 2, K7 = 7, MINUS = 11, AT = 26, K0 = 10 };
    ansi_fresh();

    /* fault 1: A pressed while the lifted ' is held ends ': ' then A uppercase */
    scan(1, DOWN(LSHIFT)); scan(1, DOWN(K7)); scan(1, DOWN(A)); scan(1, UP(A)); scan(1, UP(K7)); scan(1, UP(LSHIFT));
    expect_seq("ANSI roll from lifted 7", 8, "02 00 00", "00", "00 00 34", "00", "02 00 00", "02 00 04", "02 00 00",
               "00");

    ansi_fresh();
    /* fault 2: LShift up and down again while the lifted ' is held: no Shift left at the end */
    scan(1, DOWN(LSHIFT)); scan(1, DOWN(K7)); scan(1, UP(LSHIFT)); scan(1, DOWN(LSHIFT)); scan(1, UP(K7));
    scan(1, UP(LSHIFT));
    expect_seq("ANSI LShift re-pressed under lifted 7", 6, "02 00 00", "00", "00 00 34", "00", "02 00 00", "00");
    CHECK(keys_mods() == 0, "ANSI LShift re-pressed under lifted 7: no Shift held (mods %02X)", keys_mods());
    tap(A);
    expect_seq("ANSI LShift re-pressed under lifted 7: then a", 2, "00 00 04", "00");

    ansi_fresh();
    /* a roll from a kept-Shift translation: " ends at A's press, A stays shifted */
    scan(1, DOWN(LSHIFT)); scan(1, DOWN(K2)); scan(1, DOWN(A)); scan(1, UP(K2)); scan(1, UP(A)); scan(1, UP(LSHIFT));
    expect_seq("ANSI roll from kept 2", 6, "02 00 00", "02 00 34", "02 00 00", "02 00 04", "02 00 00", "00");

    ansi_fresh();
    /* a roll from a lifted translation to another lifted one (' then =) */
    scan(1, DOWN(LSHIFT)); scan(1, DOWN(K7)); scan(1, DOWN(MINUS)); scan(1, UP(K7)); scan(1, UP(MINUS));
    scan(1, UP(LSHIFT));
    expect_seq("ANSI roll lifted 7 to lifted -", 10, "02 00 00", "00", "00 00 34", "00", "02 00 00", "00", "00 00 2E",
               "00", "02 00 00", "00");

    ansi_fresh();
    /* no roll: unchanged */
    scan(1, DOWN(LSHIFT)); tap(K7); tap(A); scan(1, UP(LSHIFT));
    expect_seq("ANSI no roll", 8, "02 00 00", "00", "00 00 34", "00", "02 00 00", "02 00 04", "02 00 00", "00");

    ansi_fresh();
    /* LShift released while the lifted ' is held, then ': Shift stays off */
    scan(1, DOWN(LSHIFT)); scan(1, DOWN(K7)); scan(1, UP(LSHIFT)); scan(1, UP(K7));
    expect_seq("ANSI LShift up under lifted 7", 4, "02 00 00", "00", "00 00 34", "00");
    CHECK(keys_mods() == 0, "ANSI LShift up under lifted 7: no Shift held (mods %02X)", keys_mods());
    tap(LSHIFT);
    expect_seq("ANSI LShift up under lifted 7: LShift after", 2, "02 00 00", "00");

    ansi_fresh();
    /* 0 with LShift sends nothing and ends nothing */
    scan(1, DOWN(LSHIFT)); scan(1, DOWN(K7)); scan(1, DOWN(K0)); scan(1, UP(K0)); scan(1, UP(K7)); scan(1, UP(LSHIFT));
    expect_seq("ANSI 0 under lifted 7", 6, "02 00 00", "00", "00 00 34", "00", "02 00 00", "00");
    CHECK(keys_mods() == 0, "ANSI 0 under lifted 7: no Shift held");
    g_qseen = g_nqlog;

    ansi_fresh();
    /* any interleaving: once everything is up, the host has no Shift; while only LShift is held, it has Shift */
    static const int KS[] = {LSHIFT, LSHIFT, K7, MINUS, AT, K2, A, K0};
    uint32_t seed = 12345u;
    bool down[69] = {false};
    int ops[40], nops;
    for (int run = 0; run < 400; run++) {
        rp_queue_reset(); /* nothing drains the queue (256) here, and the change log holds 1024 */
        g_nqlog = g_qseen = 0;
        int q0 = 0, bad = 0;
        nops = 0;
        for (int step = 0; step < 12; step++) {
            seed = seed * 1103515245u + 12345u;
            int k = KS[(seed >> 16) % (sizeof KS / sizeof KS[0])];
            down[k] = !down[k];
            ops[nops++] = down[k] ? DOWN(k) : UP(k);
            scan(1, ops[nops - 1]);
        }
        for (unsigned i = 0; i < sizeof KS / sizeof KS[0]; i++) {
            int k = KS[i];
            if (down[k] && k != LSHIFT) {
                down[k] = false;
                ops[nops++] = UP(k);
                scan(1, UP(k));
            }
        }
        if (down[LSHIFT] && keys_mods() != 0x02u) {
            bad = 1;
            CHECK(0, "ANSI interleavings: run %d: LShift alone held, mods %02X", run, keys_mods());
        }
        if (down[LSHIFT]) {
            down[LSHIFT] = false;
            ops[nops++] = UP(LSHIFT);
            scan(1, UP(LSHIFT));
        }
        if (keys_mods() != 0) {
            bad = 1;
            CHECK(0, "ANSI interleavings: run %d: all up, mods %02X", run, keys_mods());
        }
        g_qseen = g_nqlog;
        kb_report_t r = last_kb();
        if (r.mods != 0) {
            bad = 1;
            CHECK(0, "ANSI interleavings: run %d: last report mods %02X", run, r.mods);
        }
        if (bad) { /* the edges (+k down, -k up) and the changes they produced */
            printf("    edges:");
            for (int i = 0; i < nops; i++) {
                printf(" %s%d", ops[i] >= 0 ? "+" : "-", ops[i] >= 0 ? ops[i] : ~ops[i]);
            }
            printf("\n    changes:");
            for (g_qseen = q0; g_qseen < g_nqlog;) {
                char c[64];
                take(c);
                printf(" [%s]", c);
            }
            printf("\n");
            break;
        }
    }
    CHECK(ansi_on(), "ANSI interleavings: still in ANSI mode");
    tap(ESC);
    CHECK(!ansi_on(), "ANSI shift: Esc leaves");
}
#endif

#if !MAIN
static void test_recovery_keymap(void)
{
    setup_keys();
    enum { FN = 56, Q = 16, P = 25, LCTRL = 29, RSHIFT = 55, KANA = 63 };
    tap(KANA);
    expect_seq("recovery カナ = RGUI", 2, "80 00 00", "00");
    scan(1, DOWN(FN)); tap(Q); scan(1, UP(FN));
    expect_none("recovery Fn+Q does nothing");
    scan(1, DOWN(FN)); tap(P); scan(1, UP(FN));
    expect_seq("recovery Fn+P = Pause", 2, "00 00 48", "00");
    scan(1, DOWN(FN)); tap(LCTRL); tap(RSHIFT); scan(1, UP(FN));
    expect_seq("recovery Fn+Ctrl, Fn+RShift transparent", 4, "01", "00", "20", "00");
    CHECK(keymap_get(2, 0) == 0 && keymap_get(3, 12) == 0, "recovery: no layers 2 and 3");
}
#endif

/* ================================================================================================== */
/* usb.md 15: report formatting, consumer, pipeline                                                     */
/* ================================================================================================== */

static kb_report_t kb(uint8_t mods, const char *slots)
{
    kb_report_t r;
    memset(&r, 0, sizeof r);
    r.mods = mods;
    unhex(slots, r.slots, 6);
    for (int i = 0; i < 6; i++) {
        if (r.slots[i]) {
            r.bitmap[r.slots[i] >> 3] |= (uint8_t)(1u << (r.slots[i] & 7));
        }
    }
    return r;
}

static void test_formatting(void)
{
    struct {
        kb_report_t r;
        const char *boot, *nkro;
    } v[4];
    v[0].r = kb(0, "");
    v[0].boot = "00 00 00 00 00 00 00 00";
    v[0].nkro = "02 00";
    v[1].r = kb(0x02, "04");
    v[1].boot = "02 00 04 00 00 00 00 00";
    v[1].nkro = "02 00 10 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 02";
    v[2].r = kb(0, "04 05");
    v[2].boot = "00 00 04 05 00 00 00 00";
    v[2].nkro = "02 00 30";
    v[3].r = kb(0x80, "2C");
    v[3].boot = "80 00 2C 00 00 00 00 00";
    v[3].nkro = "02 00 00 00 00 00 00 10 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 80";
    for (int i = 0; i < 4; i++) {
        uint8_t b[8], n[31], wb[8], wn[31];
        report_format_boot(&v[i].r, b, g_now);
        report_format_nkro(&v[i].r, n, g_now);
        unhex(v[i].boot, wb, 8);
        unhex(v[i].nkro, wn, 31);
        CHECK(!memcmp(b, wb, 8), "usb.md 15 boot report %d", i);
        CHECK(!memcmp(n, wn, 31), "usb.md 15 NKRO report %d", i);
    }
}

static void service_until_idle(int max)
{
    for (int i = 0; i < max; i++) {
        for (unsigned j = 0; j < ITF_COUNT; j++) {
            g_ep_ready[j] = true; /* the host polls every interface each pass */
        }
        report_usb_service(g_now);
        g_now++;
    }
    for (unsigned j = 0; j < ITF_COUNT; j++) {
        g_ep_ready[j] = true;
    }
}

static void expect_sent(const char *name, int n, ...)
{
    va_list ap;
    va_start(ap, n);
    CHECK(g_nsent == n, "%s: %d reports sent, want %d", name, g_nsent, n);
    for (int i = 0; i < n && i < g_nsent; i++) {
        const char *want = va_arg(ap, const char *);
        uint8_t wb[64];
        unhex(want, wb, 64);
        char got[200], ws[200];
        hex(got, g_sent[i].data, g_sent[i].len);
        unsigned wl = 0;
        for (const char *p = want; *p; p++) {
            if (*p != ' ' && (p == want || p[-1] == ' ')) {
                wl++;
            }
        }
        hex(ws, wb, wl);
        CHECK(g_sent[i].itf == ITF_MEDIA && !strcmp(got, ws), "%s: report %d: got %s want %s", name, i + 1, got,
              ws);
    }
    va_end(ap);
    g_nsent = 0;
}

static void test_consumer(void)
{
    report_state_clear();
    g_auto_ready = false;
    report_consumer(0x0E9); report_consumer(0); service_until_idle(20);
    expect_sent("Vol+ press, release", 2, "01 20", "01 00");
    report_consumer(0x0CD); report_consumer(0); service_until_idle(20);
    expect_sent("Play/Pause", 2, "03 40", "03 00");
    report_consumer(0x0B5); report_consumer(0); service_until_idle(20);
    expect_sent("Next", 2, "04 01", "04 00");
    report_consumer(0x0E2); report_consumer(0x0B6); report_consumer(0); service_until_idle(20);
    expect_sent("Mute, then Previous, release", 4, "01 10", "01 00", "03 80", "03 00");
    report_consumer(0x0E9); service_until_idle(20); g_nsent = 0;
    report_consumer(0x0B5); service_until_idle(20);
    expect_sent("0x0B5 while Vol+ active", 2, "01 00", "04 01");
    report_consumer(0); service_until_idle(20); g_nsent = 0;
    report_consumer(0x221); service_until_idle(20);
    expect_sent("unmapped 0x221", 0);
    CHECK(report_consumer_active_id() == 0, "no active ID after an unmapped usage");
    /* release with no active ID: nothing */
    report_consumer(0); service_until_idle(20);
    expect_sent("release with no active ID", 0);
    /* GET_REPORT for consumer IDs */
    report_consumer(0x0CD); service_until_idle(20); g_nsent = 0;
    uint8_t b[64];
    CHECK(report_get(ITF_MEDIA, 3, b, 64, g_now) == 2 && b[0] == 3 && b[1] == 0x40, "GET_REPORT id 3: 03 40");
    CHECK(report_get(ITF_MEDIA, 1, b, 64, g_now) == 2 && b[0] == 1 && b[1] == 0, "GET_REPORT id 1: 01 00");
    CHECK(report_get(ITF_MEDIA, 5, b, 64, g_now) == 0, "GET_REPORT id 5: STALL");
    CHECK(report_get(ITF_VENDOR, 0, b, 64, g_now) == 0, "GET_REPORT interface 2: STALL");
    g_auto_ready = true;
}

static void test_pipeline(void)
{
    report_state_clear();
    g_q_cap = 256;
    g_nqlog = 0;
    g_qseen = 0;
    g_nsent = 0;
    /* GET_REPORT keyboard (deliberate difference: real contents) */
    kb_report_t a = kb(0x02, "04");
    report_keyboard(&a);
    uint8_t b[64];
    CHECK(report_get(ITF_KEYBOARD, 0, b, 64, g_now) == 8 && b[0] == 2 && b[2] == 4, "GET_REPORT itf 0: boot report");
    CHECK(report_get(ITF_KEYBOARD, 0, b, 3, g_now) == 3, "GET_REPORT: at most wLength bytes");
    CHECK(report_get(ITF_MEDIA, 2, b, 64, g_now) == 31 && b[0] == 2 && b[2] == 0x10 && b[30] == 2,
          "GET_REPORT itf 1 id 2: NKRO report");
    CHECK(report_get(ITF_KEYBOARD, 1, b, 64, g_now) == 0, "GET_REPORT itf 0 id 1: STALL");
    rp_queue_reset();

    /* Mount with "A held": the first IN report after mount carries A */
    g_mounted = false;
    a = kb(0, "04");
    report_keyboard(&a);
    CHECK(rp_queue_empty(), "not mounted: nothing queued");
    g_mounted = true;
    report_resync();
    g_protocol0 = HID_PROTOCOL_REPORT_MODE;
    g_auto_ready = false;
    service_until_idle(10);
#if MAIN
    CHECK(g_nsent == 1 && g_sent[0].itf == ITF_MEDIA && g_sent[0].data[2] == 0x10,
          "mount resync: NKRO report with A, consumer entry sends nothing");
#else
    CHECK(g_nsent == 1 && g_sent[0].itf == ITF_KEYBOARD && g_sent[0].data[2] == 0x04,
          "mount resync: boot report with A (recovery), consumer entry sends nothing");
#endif
    g_nsent = 0;
#if MAIN
    /* boot protocol on interface 0 */
    g_protocol0 = HID_PROTOCOL_BOOT_MODE;
    report_keyboard(&a);
    service_until_idle(10);
    CHECK(g_nsent == 1 && g_sent[0].itf == ITF_KEYBOARD && g_sent[0].len == 8, "main, boot protocol: interface 0");
    g_protocol0 = HID_PROTOCOL_REPORT_MODE;
    g_nsent = 0;
    /* the IN endpoint of the interface it goes out on (deliberate difference) */
    report_keyboard(&a);
    g_ep_ready[ITF_KEYBOARD] = false;
    g_ep_ready[ITF_MEDIA] = true;
    report_usb_service(g_now);
    CHECK(g_nsent == 1, "NKRO report goes out while interface 0's endpoint is busy");
    g_nsent = 0;
#endif

    /* 20 changes in a burst, host polling every 1 ms, queue 12 */
    g_q_cap = HID_QUEUE_DEPTH;
    for (int i = 0; i < 20; i++) {
        kb_report_t r = kb(0, "");
        r.slots[0] = (uint8_t)(4 + i);
        r.bitmap[(4 + i) >> 3] |= (uint8_t)(1u << ((4 + i) & 7));
        if (!report_keyboard(&r)) {
            CHECK(0, "burst: producer dropped entry %d", i);
        }
        if (g_q_count == g_q_cap) { /* the producer's 1 ms wait: the host polls once */
            g_ep_ready[ITF_KEYBOARD] = g_ep_ready[ITF_MEDIA] = true;
            report_usb_service(g_now);
        }
    }
    service_until_idle(40);
    CHECK(g_nsent == 20, "burst: all 20 changes reached the host (%d)", g_nsent);
    bool order = true;
    for (int i = 0; i < g_nsent; i++) {
#if MAIN
        order &= ((g_sent[i].data[2 + ((4 + i) >> 3)] >> ((4 + i) & 7)) & 1) != 0;
#else
        order &= g_sent[i].data[2] == 4 + i;
#endif
    }
    CHECK(order, "burst: in order");
    g_nsent = 0;

    /* tasks.md test vector 4: queue full, host not polling: drop after 8 x 1 ms, resync later */
    for (unsigned i = 0; i < g_q_cap; i++) {
        report_keyboard(&a);
    }
    uint32_t t0 = g_now;
    kb_report_t fin = kb(0, "05");
    bool ok = report_keyboard(&fin);
    CHECK(!ok && g_now - t0 == RP_ENQUEUE_TRIES, "full queue: the producer returns after 8 x 1 ms, dropped");
    report_consumer(0x0E9);
    report_consumer(0);
    service_until_idle(100);
    /* after the queue drained: resync queues latest keyboard + consumer usage */
    CHECK(rp_queue_empty(), "queue drained");
    int last_kb_i = -1;
    for (int i = 0; i < g_nsent; i++) {
        if (g_sent[i].len == 8 || g_sent[i].len == 31) {
            last_kb_i = i;
        }
    }
#if MAIN
    CHECK(last_kb_i >= 0 && (g_sent[last_kb_i].data[2] & 0x20), "the final state (B) is delivered after a drop");
#else
    CHECK(last_kb_i >= 0 && g_sent[last_kb_i].data[2] == 0x05, "the final state (B) is delivered after a drop");
#endif
    g_nsent = 0;

    /* suspended: remote wakeup requested, nothing queued; resume resync sends the state */
    g_suspended = true;
    g_rw_armed = true;
    a = kb(0, "04");
    CHECK(report_keyboard(&a) && rp_queue_empty(), "suspended: nothing queued, success");
    CHECK(report_take_wakeup_request(), "suspended, remote wakeup armed: wakeup requested");
    g_suspended = false;
    report_resync();
    service_until_idle(10);
    CHECK(g_nsent == 1, "resume: the resync sends the held key");
    g_nsent = 0;

    /* Bluetooth output: the USB queue and the latest-state copies are not touched */
    g_bt = true;
    kb_report_t z = kb(0, "1D");
    report_keyboard(&z);
    g_bt = false;
    CHECK(rp_queue_empty(), "Bluetooth output: nothing queued");
    CHECK(report_get(ITF_KEYBOARD, 0, b, 64, g_now) == 8 && b[2] == 4, "Bluetooth output: latest USB state kept");
    g_auto_ready = true;
}

/* ================================================================================================== */
/* descriptors (blobs for Python's hashes) and dumps                                                    */
/* ================================================================================================== */

static void dump(const char *dir)
{
    char p[512];
    FILE *f;
#define OPEN(name)                                                                                          \
    snprintf(p, sizeof p, "%s/%s", dir, name);                                                              \
    f = fopen(p, "wb");
    OPEN("device.bin");
    fwrite(usb_desc_device(), 1, 18, f);
    fclose(f);
    uint16_t n;
    const uint8_t *c = usb_desc_configuration(&n);
    OPEN("configuration.bin");
    fwrite(c, 1, n, f);
    fclose(f);
    for (uint8_t i = 0; i < 5; i++) {
        const uint8_t *r = usb_desc_report(i, &n);
        char nm[32];
        sprintf(nm, "report%u.bin", i);
        OPEN(nm);
        if (r) {
            fwrite(r, 1, n, f);
        }
        fclose(f);
    }
    OPEN("strings.txt");
    for (uint8_t i = 0; i < 9; i++) {
        uint16_t s[32];
        uint16_t len = usb_desc_string(i, s);
        fprintf(f, "%u ", i);
        for (unsigned j = 0; j < len; j++) {
            fprintf(f, "%02X", ((const uint8_t *)s)[j]);
        }
        fprintf(f, "\n");
    }
    fclose(f);
    OPEN("manifest.bin");
    fwrite(usb_manifest(), 1, 63, f);
    fclose(f);
#if MAIN
    OPEN("via_to_stored.bin");
    for (uint32_t v = 0; v < 65536; v++) {
        uint32_t s = via_to_stored((uint16_t)v);
        uint8_t w[4] = {(uint8_t)s, (uint8_t)(s >> 8), (uint8_t)(s >> 16), (uint8_t)(s >> 24)};
        fwrite(w, 1, 4, f);
    }
    fclose(f);
    OPEN("round_trip.bin");
    for (uint32_t v = 0; v < 65536; v++) {
        uint16_t r = stored_to_via(via_to_stored((uint16_t)v));
        uint8_t w[2] = {(uint8_t)r, (uint8_t)(r >> 8)};
        fwrite(w, 1, 2, f);
    }
    fclose(f);
    keymap_load_defaults();
#endif
    OPEN("keymap.bin");
    for (unsigned l = 0; l < KEYMAP_LAYERS; l++) {
        for (unsigned k = 0; k < KEY_COUNT; k++) {
            uint32_t s = keymap_get(l, k);
            uint8_t w[4] = {(uint8_t)s, (uint8_t)(s >> 8), (uint8_t)(s >> 16), (uint8_t)(s >> 24)};
            fwrite(w, 1, 4, f);
        }
    }
    fclose(f);
    OPEN("key_index.txt");
    for (unsigned k = 0; k < KEY_COUNT; k++) {
        uint8_t r, cc;
        key_position(k, &r, &cc);
        fprintf(f, "%u,%u\n", r, cc);
    }
    fclose(f);
}

/* ================================================================================================== */
/* main                                                                                                */
/* ================================================================================================== */

#include "host_kuv_test_2.inc"

typedef struct {
    const char *name;
    void (*fn)(void);
} test_t;

static const test_t TESTS[] = {
    {"keys.md 13 K-vectors, tasks.md row events", test_k_vectors},
#if MAIN
    {"ANSI mode: translated keys end at the next key, Shift from the physical LShift (1.1.3)", test_ansi_shift},
#endif
#if !MAIN
    {"recovery keymap (keys.md 11.2)", test_recovery_keymap},
#endif
    {"usb.md 15 report formatting", test_formatting},
    {"usb.md 15 consumer reports", test_consumer},
    {"usb.md 8 pipeline (queue, resync, suspend, GET_REPORT)", test_pipeline},
    TESTS_2
};

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "dump")) {
        dump(argv[2]);
        return 0;
    }
    int failed = 0;
    for (unsigned i = 0; i < sizeof TESTS / sizeof TESTS[0]; i++) {
        fflush(stdout);
        pid_t pid = fork();
        if (pid == 0) {
            TESTS[i].fn();
            fflush(stdout);
            _exit(g_fail ? 1 : 0);
        }
        int st = 0;
        waitpid(pid, &st, 0);
        int ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;
        printf("  %s  %s\n", ok ? "ok  " : "FAIL", TESTS[i].name);
        failed += !ok;
    }
    return failed ? 1 : 0;
}
