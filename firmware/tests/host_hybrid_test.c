/*
 * Host tests for the hybrid module (firmware/hybrid), compiled with the host compiler, -DHYBRID_HOST and
 * -DPLATFORM_HOST_MODEL, once per variant.
 *
 *  - The radio link at the wire level against a simulated SPI master with the STM32 slave's transmit buffer and
 *    shift register (archived-docs/20261202/spec/hybrid.md 15 vectors 1-19): framing, the reply marker, polls, follow-ups,
 *    notifications, the queue and its overflow resync, discarded events, consumer map, attention back-off.
 *  - The pure state machines: battery levels and the 3-sample rule, the power button (ON), the OFF button in ms
 *    and LPTIM ticks (vectors 22-23), LED overrides and the refresh period (10).
 *  - The settings-record writer (eeprom.md "Save" and vector 4) with injected EEPROM write failures.
 *  - hybrid_task.c itself, with fakes for the hardware, the scan module, the report pipeline and the RTOS, and a
 *    simulated radio: automatic selection, profile keys, output selection and toggle, power-source changes,
 *    power-off to soft-OFF and wake, STOP entry, critical battery to deep OFF (vectors 3, 10-14, 20, 24-27).
 *  - The radio record (usb.md 7.5 sub 0x05): layout, CRC, surviving a simulated reset (the record is a global the
 *    "reset" does not touch, as .noinit), clearing when corrupted, saturation, each counter and event on the
 *    radio simulation; and the attention-pulse timing at 4 and 32 MHz (hybrid.md 5.6).
 *  - The request log (usb.md 7.5 sub 0x06): layout and ring, the CRC covering it, surviving a reset, clearing;
 *    each event on the radio simulation and through hybrid_task.c, including the second battery test's suspect
 *    (an idle request pending, a select press refused with reason 2) and the 10 s stale rule.
 *
 * SPDX-License-Identifier: MIT
 */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "cm0plus.h"
#include "eeprom_word.h"
#include "hybrid_hw.h"
#include "hybrid_link.h"
#include "hybrid_logic.h"
#include "indicators.h"
#include "output.h"
#include "platform.h"
#include "radio_record.h"
#include "scan.h"
#include "settings_needs.h"
#include "settings_record.h"
#include "stm32l072_regs.h"
#if !defined(IKAROSU_VARIANT_RECOVERY)
#include "settings_writer.h"
#endif

static int failures, checks;
#define CHECK(cond, ...)                                \
    do {                                                \
        checks++;                                       \
        if (!(cond)) {                                  \
            failures++;                                 \
            printf("FAIL %s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                        \
            printf("\n");                               \
        }                                               \
    } while (0)

/* ---- platform / core stubs -------------------------------------------------------------------------------- */

volatile uint32_t platform_core_clock_hz = PLATFORM_CORE_CLOCK_USB_HZ;
static uint32_t primask;
void cpu_irq_disable(void) { primask = 1u; }
void cpu_irq_enable(void) { primask = 0u; }
uint32_t cpu_primask_get(void) { return primask; }
void cpu_primask_set(uint32_t v) { primask = v & 1u; }
void host_model_step(void) {}
static uint8_t dummy_mem[4096];
void *host_mem(uintptr_t a) { return &dummy_mem[a & 0xFFCu]; }

static jmp_buf reset_jmp;
static int reset_armed, resets, reset_why;
void platform_reset_why(uint8_t why)
{
    resets++;
    reset_why = why;
    link_record_state(&g_link); /* as hybrid_hw.c's platform_hook_pre_reset */
    rrec_pre_reset(why, rrec_now());
    if (reset_armed) {
        longjmp(reset_jmp, 1);
    }
    printf("unexpected platform_reset\n");
    exit(2);
}
void platform_reset(void) { platform_reset_why(PLATFORM_RESET_OTHER); }

/* ---- simulated time and RTOS ------------------------------------------------------------------------------ */

static uint32_t T;
static int notified;
TaskHandle_t scan_task_handle = (TaskHandle_t)1;
static void radio_run(void);
static uint32_t usb_plug_at; /* T at which USB power appears (0 = never) */
static bool pin_bat;
TickType_t xTaskGetTickCount(void) { return T; }
void vTaskDelay(TickType_t t)
{
    T += t;
    if (usb_plug_at && T >= usb_plug_at) {
        pin_bat = false;
        usb_plug_at = 0;
    }
    radio_run();
}
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t t)
{
    (void)clear;
    if (notified) {
        notified = 0;
        T += 1u;
        radio_run();
        return 1u;
    }
    T += t;
    radio_run();
    return 0u;
}
BaseType_t xTaskNotifyGive(TaskHandle_t h)
{
    (void)h;
    notified = 1;
    return pdTRUE;
}
void host_critical_enter(void) {}
void host_critical_exit(void) {}

/* ---- simulated SPI slave (STM32 transmit buffer + shift register) and master exchanges ------------------- */

static uint8_t txbuf, shift;
static bool txfull, txeie;

static void spi_reset(void)
{
    txbuf = 0u;
    txfull = true; /* primed with 0x00 */
    shift = 0u;
    txeie = false;
}

static void isr_tx(void)
{
    if (txeie && !txfull) {
        bool last;
        txbuf = link_tx_next(&g_link, &last);
        txfull = true;
        if (last) {
            txeie = false;
        }
    }
}

static uint8_t spi_byte(uint8_t mosi)
{
    if (txfull) { /* frame start: the buffer moves into the shift register */
        shift = txbuf;
        txfull = false;
    }
    isr_tx();
    uint8_t miso = shift;
    if (link_rx(&g_link, mosi, T)) { /* RXNE */
        txbuf = g_link.reply[0];
        txfull = true;
        txeie = true;
    }
    isr_tx();
    return miso;
}

static void xfer(const uint8_t *mosi, unsigned n, uint8_t *miso)
{
    for (unsigned i = 0; i < n; i++) {
        uint8_t b = spi_byte(mosi[i]);
        if (miso) {
            miso[i] = b;
        }
    }
}

static bool seq_eq(const uint8_t *a, const char *hex)
{
    unsigned v, i = 0;
    int k;
    while (sscanf(hex, "%2x%n", &v, &k) == 1) {
        if (a[i++] != (uint8_t)v) {
            return false;
        }
        hex += k;
        while (*hex == ' ') {
            hex++;
        }
    }
    return true;
}

static void poll(uint8_t out[10])
{
    static const uint8_t cmd[10] = {0x02};
    xfer(cmd, 10, out);
}

static void dump(const char *what, const uint8_t *p, unsigned n)
{
    printf("  %s:", what);
    for (unsigned i = 0; i < n; i++) {
        printf(" %02X", p[i]);
    }
    printf("\n");
}

/* ---- the simulated radio (for the task tests) -------------------------------------------------------------- */

static struct {
    bool alive;
    bool hello_done;
    bool connect_on_select;
    bool disconnect_on_idle;
    int connected;
    int selects, pairs, idles, batteries;
    uint8_t last_select, last_pair, last_battery;
    uint8_t log[256][8];
    int nlog;
} R;
static int attn_pending, attn_count;

static void radio_notify(uint8_t v)
{
    uint8_t c[2] = {0x83, v};
    xfer(c, 2, NULL);
}

static void radio_run(void)
{
    if (!R.alive) {
        return;
    }
    if (!R.hello_done) {
        uint8_t c[3] = {0x01, 0, 0};
        xfer(c, 3, NULL);
        R.hello_done = true;
    }
    if (!attn_pending) {
        return;
    }
    attn_pending = 0;
    for (int k = 0; k < 32; k++) {
        uint8_t out[10];
        poll(out);
        uint8_t *p = &out[2];
        if (p[0] == 0x10) {
            uint8_t c[3] = {0x06, 0, 0}, o[3];
            xfer(c, 3, o);
            R.selects++;
            R.last_select = o[2];
            if (R.connect_on_select) {
                R.connected = o[2];
                radio_notify((uint8_t)((o[2] << 4) | 3u));
            }
        } else if (p[0] == 0x40) {
            uint8_t c[4] = {0x03, 0, 0, 0}, o[4];
            xfer(c, 4, o);
            if (o[2] == 0x01) {
                R.pairs++;
                R.last_pair = o[3];
                radio_notify(0x02); /* advertising */
                R.connected = -1;
            } else if (o[2] == 0x10) {
                R.idles++;
                if (R.connected >= 0 && R.disconnect_on_idle) {
                    R.connected = -1;
                    radio_notify(0x01);
                }
            }
        } else if (p[0] == 0x80) {
            uint8_t c[3] = {0x05, 0, 0}, o[3];
            xfer(c, 3, o);
            R.batteries++;
            R.last_battery = o[2];
        } else if (R.nlog < 256) {
            memcpy(R.log[R.nlog++], p, 8);
        }
        if (!link_has_work(&g_link)) {
            break;
        }
    }
}

/* ---- hardware fakes (hybrid_hw.h) -------------------------------------------------------------------------- */

static bool pin_btn, pin_pb9 = true, pin_pb8 = true, pin_pb7 = true;
static int clock_switches;
static bool clock_battery;
volatile bool hyb_wake_armed;
static int stop_calls;
static bool stop_deep, stop_held, stop_result;

void hyb_hw_init(void) { spi_reset(); }
static uint32_t fake_csr = 0x0C000000u; /* RCC_CSR at the simulated boot: POR + PIN */
uint32_t hyb_reset_csr(void) { return fake_csr; }
uint32_t rrec_now(void) { return T; }
bool hyb_pin_battery(void) { return pin_bat; }
bool hyb_pin_button(void) { return pin_btn; }
uint8_t hyb_pin_level(void) { return hyb_battery_level(pin_bat, pin_pb9, pin_pb8, pin_pb7); }
bool hyb_spi_busy(void) { return false; }
void hyb_attention_pulse(void)
{
    attn_count++;
    attn_pending = 1;
}
void hyb_clock_switch(bool battery)
{
    clock_switches++;
    clock_battery = battery;
    platform_core_clock_hz = battery ? 4000000u : 32000000u;
}
void hyb_wake_irqs(bool on) { hyb_wake_armed = on; }
void hyb_link_reset(void)
{
    link_reset_after_stop(&g_link);
    spi_reset();
}
void hyb_link_discard(void)
{
    link_drop_request(&g_link, rrec_now());
    g_link.reply_active = false;
    spi_reset();
}
bool hyb_stop(bool deep, bool held)
{
    stop_calls++;
    stop_deep = deep;
    stop_held = held;
    link_reset_after_stop(&g_link);
    spi_reset();
    return stop_result;
}

/* ---- scan module fakes -------------------------------------------------------------------------------------- */

static int timer_stops, timer_rearms, sensor_offs, sensor_ons, publishes;
static bool sensor_off_all;
uint16_t scan_live[5];
void scan_timer_stop(void) { timer_stops++; }
void scan_timer_rearm(void) { timer_rearms++; }
void scan_sensor_off(bool all) { sensor_offs++; sensor_off_all = all; }
void scan_sensor_on(void) { sensor_ons++; }
void scan_publish_released(void) { publishes++; }
bool scan_probe_pass(uint16_t s[5])
{
    memset(s, 0, 10);
    return false;
}
bool scan_power_prepare_switch(void) { return true; }
bool scan_power_finish_switch(bool b) { (void)b; return true; }
uint32_t indicators_refresh(uint32_t now) { return now; }

/* ---- report pipeline fake: Bluetooth diversion as usb.md 8.1 ------------------------------------------------ */

static int usb_reports;
bool report_keyboard(const kb_report_t *r)
{
    if (output_is_bluetooth()) {
        return output_bluetooth_keyboard(r);
    }
    usb_reports++;
    return true;
}
bool report_consumer(uint16_t u)
{
    if (output_is_bluetooth()) {
        return output_bluetooth_consumer(u);
    }
    usb_reports++;
    return true;
}

/* ---- EEPROM fake (settings record area) --------------------------------------------------------------------- */

static uint8_t ee[SETTINGS_RECORD_SIZE];
static int ee_writes, ee_fail_at = -1;
static uint32_t ee_times[200];
static uint32_t ee_addrs[200];

uint32_t eeprom_word_read(uint32_t addr)
{
    uint32_t o = addr - SETTINGS_RECORD_ADDR;
    if (o + 4u > SETTINGS_RECORD_SIZE) {
        return 0u;
    }
    return (uint32_t)ee[o] | ((uint32_t)ee[o + 1] << 8) | ((uint32_t)ee[o + 2] << 16) | ((uint32_t)ee[o + 3] << 24);
}

bool eeprom_word_write(uint32_t addr, uint32_t v)
{
    uint32_t o = addr - SETTINGS_RECORD_ADDR;
    if (o + 4u > SETTINGS_RECORD_SIZE || (o & 3u)) {
        return false;
    }
    if (eeprom_word_read(addr) == v) {
        return true;
    }
    if (ee_writes < 200) {
        ee_times[ee_writes] = T;
        ee_addrs[ee_writes] = o;
    }
    if (ee_writes++ == ee_fail_at) {
        return false; /* error flags set, nothing stored */
    }
    ee[o] = (uint8_t)v;
    ee[o + 1] = (uint8_t)(v >> 8);
    ee[o + 2] = (uint8_t)(v >> 16);
    ee[o + 3] = (uint8_t)(v >> 24);
    return true;
}

/* ============================================================================================================ */
/* 1. Radio link at the wire level                                                                              */
/* ============================================================================================================ */

static void link_fresh(void)
{
    link_init(&g_link);
    spi_reset();
}

static void test_link(void)
{
    uint8_t o[16];

    /* Vector 1: hello */
    link_fresh();
    xfer((const uint8_t[]){0x01, 0, 0}, 3, o);
    CHECK(seq_eq(o, "00 AA E5") && g_link.hello, "v1 hello");

    /* Vector 2: poll with nothing pending: the current keyboard packet, then 00 */
    poll(o);
    CHECK(seq_eq(o, "00 AA 01 00 00 00 00 00 00 00"), "v2 poll");
    xfer((const uint8_t[]){0x00, 0x00}, 2, o);
    CHECK(o[0] == 0 && o[1] == 0, "transmit register 00 after a reply");

    /* Vector 16: battery before any report */
    xfer((const uint8_t[]){0x05, 0, 0}, 3, o);
    CHECK(seq_eq(o, "00 AA FF"), "v16 battery FF");

    /* Vector 3 (link part): select pending -> poll 10, follow-up 06 -> slot */
    CHECK(link_request_profile(&g_link, 0, false, 0), "select accepted");
    CHECK(link_has_work(&g_link), "work pending");
    poll(o);
    CHECK(seq_eq(o, "00 AA 10 00 00 00 00 00 00 00") && g_link.req_polled, "v3 poll announces select");
    xfer((const uint8_t[]){0x06, 0, 0}, 3, o);
    CHECK(seq_eq(o, "00 AA 00") && g_link.req == LINK_REQ_NONE, "v3 select follow-up");
    /* a select leaves two released packets queued */
    poll(o);
    CHECK(seq_eq(o, "00 AA 01 00 00 00 00 00 00 00"), "released keyboard queued");
    poll(o);
    CHECK(seq_eq(o, "00 AA 02 00 00 00 00 00 00 00"), "released consumer queued");
    CHECK(g_link.q_count == 0, "queue drained");

    /* Vector 4: LShift + A */
    const uint8_t keys_a[6] = {0x04, 0, 0, 0, 0, 0};
    link_queue_keyboard(&g_link, 0x02, keys_a);
    poll(o);
    CHECK(seq_eq(o, "00 AA 01 02 04 00 00 00 00 00"), "v4 LShift+A");
    /* Vectors 5-8: consumer */
    static const struct { uint16_t u; const char *pkt; } cv[] = {
        {0x0E9, "00 AA 02 20 00 00 00 00 00 00"},
        {0x0CD, "00 AA 02 00 00 10 00 00 00 00"},
        {0x0B5, "00 AA 02 00 00 20 00 00 00 00"},
        {0x221, "00 AA 02 00 20 00 00 00 00 00"},
    };
    for (unsigned i = 0; i < 4; i++) {
        CHECK(link_queue_consumer(&g_link, cv[i].u), "consumer %03X queued", cv[i].u);
        poll(o);
        CHECK(seq_eq(o, cv[i].pkt), "v5-8 consumer %03X", cv[i].u);
    }
    /* every map entry round-trips; one bit at a time */
    for (unsigned i = 0; i < 4; i++) {
        for (unsigned b = 0; b < 8; b++) {
            uint8_t by, bi;
            uint16_t u = (uint16_t[4][8]){{0x06F, 0x070, 0x030, 0x0B7, 0x0E2, 0x0E9, 0x0EA, 0x0B8},
                                          {0x087, 0x18A, 0x192, 0x088, 0x196, 0x221, 0x223, 0x224},
                                          {0x225, 0x226, 0x227, 0x22A, 0x0CD, 0x0B5, 0x0B6, 0x153},
                                          {0x154, 0x155, 0x206, 0x0B2, 0x0B3, 0x0B4, 0x003, 0x152}}[i][b];
            CHECK(link_consumer_bit(u, &by, &bi) && by == i && bi == b, "map %03X", u);
        }
    }
    /* Vector 9: usage not in the map */
    uint8_t before = g_link.q_count;
    CHECK(!link_queue_consumer(&g_link, 0x0E0) && g_link.q_count == before, "v9 unmapped usage dropped");
    CHECK(link_queue_consumer(&g_link, 0) && g_link.q_count == before + 1, "consumer release queued");
    poll(o);
    CHECK(seq_eq(o, "00 AA 02 00 00 00 00 00 00 00"), "consumer release packet");

    /* Vector 17: 9 key changes without polls -> keyboard then consumer state, queue empty after */
    link_queue_consumer(&g_link, 0x0E9);
    for (unsigned i = 0; i < 9; i++) {
        uint8_t k[6] = {(uint8_t)(0x04 + i), 0, 0, 0, 0, 0};
        link_queue_keyboard(&g_link, 0, k);
    }
    CHECK(g_link.q_count <= LINK_QUEUE_DEPTH, "queue bounded");
    /* 1 consumer + 9 keyboard = 10 > 8: the overflow left [kb, consumer] + one more keyboard packet */
    link_fresh();
    xfer((const uint8_t[]){0x01, 0, 0}, 3, o);
    for (unsigned i = 0; i < 9; i++) {
        uint8_t k[6] = {(uint8_t)(0x04 + i), 0, 0, 0, 0, 0};
        link_queue_keyboard(&g_link, 0, k);
    }
    CHECK(g_link.q_count == 2, "v17 overflow resync to two packets (%u)", g_link.q_count);
    poll(o);
    CHECK(seq_eq(o, "00 AA 01 00 0C 00 00 00 00 00"), "v17 first = current keyboard");
    poll(o);
    CHECK(seq_eq(o, "00 AA 02 00 00 00 00 00 00 00"), "v17 second = current consumer");
    CHECK(g_link.q_count == 0, "v17 queue empty");

    /* Vector 18: 03 without a polled pair/idle request -> no reply */
    xfer((const uint8_t[]){0x03, 0, 0}, 3, o);
    CHECK(o[0] == 0 && o[1] == 0 && o[2] == 0, "v18 no reply");
    link_request_idle(&g_link, false);
    xfer((const uint8_t[]){0x03, 0, 0}, 3, o);
    CHECK(o[1] == 0 && g_link.req == LINK_REQ_IDLE, "03 before the poll: no reply, request kept");
    xfer((const uint8_t[]){0x06, 0, 0}, 3, o);
    CHECK(o[1] == 0, "06 for an idle request: no reply");
    poll(o);
    CHECK(o[2] == 0x40, "idle announced as 40");
    xfer((const uint8_t[]){0x03, 0, 0, 0}, 4, o);
    CHECK(seq_eq(o, "00 AA 10 00") && g_link.req == LINK_REQ_NONE, "v14 idle follow-up 10 00");

    /* Vector 19: a key while a select is pending never reaches the radio */
    CHECK(link_request_profile(&g_link, 1, false, 0), "select 1");
    CHECK(!link_request_profile(&g_link, 2, false, 0), "second request refused while pending");
    link_queue_keyboard(&g_link, 0, keys_a);
    CHECK(g_link.q_count == 2 && g_link.kb[2] == 0, "v19 key discarded");
    poll(o);
    xfer((const uint8_t[]){0x06, 0, 0}, 3, o);
    CHECK(o[2] == 1, "select 1 follow-up");
    poll(o);
    poll(o);
    poll(o);
    CHECK(seq_eq(o, "00 AA 01 00 00 00 00 00 00 00"), "v19 poll after completion: released");

    /* Vector 11 (link part): pair connected profile 1 */
    CHECK(link_request_profile(&g_link, 1, true, 0) && g_link.pairing, "pair 1, pairing on");
    poll(o);
    CHECK(o[2] == 0x40, "v11 poll 40");
    xfer((const uint8_t[]){0x03, 0, 0, 0}, 4, o);
    CHECK(seq_eq(o, "00 AA 01 01"), "v11 follow-up 01 01");

    /* Vectors 12-13: notifications */
    xfer((const uint8_t[]){0x83, 0x02}, 2, o);
    CHECK(o[0] == 0 && o[1] == 0 && g_link.pairing && g_link.pairing_active && g_link.active_slot == LINK_NO_SLOT,
          "v12 advertising");
    link_report_battery(&g_link, 15);
    poll(o);
    xfer((const uint8_t[]){0x05, 0, 0}, 3, o);
    CHECK(seq_eq(o, "00 AA 0F") && !g_link.batt_pending, "battery fetched");
    T = 1000;
    xfer((const uint8_t[]){0x83, 0x33}, 2, o);
    CHECK(o[1] == 0 && g_link.active_slot == 3 && !g_link.pairing && g_link.link_wake && g_link.batt_pending,
          "v13 connected 3, battery re-reported");
    CHECK(link_display_active(&g_link, 1000) && g_link.display_slot == 3 && !link_display_active(&g_link, 4000),
          "v13 profile display 3 s");
    xfer((const uint8_t[]){0x83, 0x01}, 2, o);
    CHECK(g_link.active_slot == LINK_NO_SLOT && g_link.disconnected && g_link.disconnected_since == 1000,
          "disconnected");
    xfer((const uint8_t[]){0x85, 0x33}, 2, o);
    CHECK(g_link.active_slot == LINK_NO_SLOT, "0x85 value ignored");
    xfer((const uint8_t[]){0x83, 0x43}, 2, o);
    CHECK(g_link.active_slot == LINK_NO_SLOT, "slot 4 ignored");

    /* Vector 15 (link part) */
    link_fresh();
    xfer((const uint8_t[]){0x01, 0, 0}, 3, o);
    link_report_battery(&g_link, 5);
    poll(o);
    CHECK(o[2] == 0x80, "v15 poll 80");
    xfer((const uint8_t[]){0x05, 0, 0}, 3, o);
    CHECK(seq_eq(o, "00 AA 05"), "v15 battery 05");

    /* A reply cut short continues in the next exchange; its command byte is ignored */
    poll(o); /* full */
    xfer((const uint8_t[]){0x02, 0, 0}, 3, o);
    CHECK(seq_eq(o, "00 AA 01"), "cut-short reply starts");
    xfer((const uint8_t[]){0x01, 0, 0, 0, 0, 0, 0, 0}, 8, o);
    CHECK(seq_eq(o, "00 00 00 00 00 00 00 00") && g_link.reply_active == false, "rest of the reply, cmd ignored");
    xfer((const uint8_t[]){0x01, 0, 0}, 3, o);
    CHECK(seq_eq(o, "00 AA E5"), "next command answered");

    /* Unknown command and 0x00: no reply */
    xfer((const uint8_t[]){0x7F, 0, 0, 0x00, 0, 0}, 6, o);
    CHECK(seq_eq(o, "00 00 00 00 00 00"), "unknown/00: no reply");

    /* Attention back-off: 5 ms for the first five pulses, then 100 ms; reset by a byte or a packet */
    link_fresh();
    CHECK(!link_attention_take(&g_link, 0), "no attention without hello");
    xfer((const uint8_t[]){0x01, 0, 0}, 3, o);
    CHECK(!link_attention_take(&g_link, 0), "no attention without work");
    link_queue_keyboard(&g_link, 0, keys_a);
    uint32_t t = 1000;
    int pulses = 0;
    for (; t < 1300; t++) {
        pulses += link_attention_take(&g_link, t);
    }
    CHECK(pulses == 5 + 2, "5 pulses at 5 ms, then 100 ms (%d)", pulses);
    xfer((const uint8_t[]){0x00}, 1, o);
    CHECK(g_link.backoff == 0, "a byte resets the back-off");
    CHECK(link_attention_take(&g_link, t + 5) && !link_attention_take(&g_link, t + 9) &&
          link_attention_take(&g_link, t + 10), "back to 5 ms after a reset");

    /* Overrun has no model effect here (hw); after-STOP reset keeps hello */
    link_request_profile(&g_link, 2, true, 0);
    link_reset_after_stop(&g_link);
    CHECK(g_link.hello && g_link.req == LINK_REQ_NONE && g_link.q_count == 0 && !g_link.pairing &&
          g_link.active_slot == LINK_NO_SLOT && g_link.kb[0] == 1 && g_link.kb[2] == 0, "reset after STOP");
}

/* ============================================================================================================ */
/* 2. Pure state machines                                                                                       */
/* ============================================================================================================ */

static void test_logic(void)
{
    /* battery levels (6) */
    CHECK(hyb_battery_level(false, 0, 0, 0) == 100, "USB power = 100");
    CHECK(hyb_battery_level(true, 0, 1, 1) == 0, "PB9 low = 0");
    CHECK(hyb_battery_level(true, 1, 0, 0) == 5, "PB8 low = 5");
    CHECK(hyb_battery_level(true, 1, 1, 0) == 15, "PB7 low = 15");
    CHECK(hyb_battery_level(true, 1, 1, 1) == 100, "all high = 100");

    hyb_batt_t b;
    memset(&b, 0, sizeof b);
    CHECK(!hyb_batt_sample(&b, 100) && !hyb_batt_sample(&b, 100) && hyb_batt_sample(&b, 100), "first report at 3");
    CHECK(!hyb_batt_sample(&b, 100), "no repeat");
    CHECK(!hyb_batt_sample(&b, 15) && !hyb_batt_sample(&b, 100) && !hyb_batt_sample(&b, 15) &&
          !hyb_batt_sample(&b, 15), "a change needs 3 equal samples");
    CHECK(hyb_batt_sample(&b, 15) && b.reported == 15, "reported 15");

    /* button ON (12) */
    hyb_btn_t k;
    bool w;
    memset(&k, 0, sizeof k);
    hyb_btn_poll(&k, true, 0, &w);
    CHECK(hyb_btn_poll(&k, false, 300, &w) == HYB_BTN_SHORT && w, "v24 300 ms = short (and >= 100)");
    hyb_btn_poll(&k, true, 1000, &w);
    CHECK(hyb_btn_poll(&k, false, 1050, &w) == HYB_BTN_SHORT && !w, "50 ms = short, no sleep wake");
    hyb_btn_poll(&k, true, 2000, &w);
    CHECK(hyb_btn_poll(&k, false, 2500, &w) == HYB_BTN_SHORT, "500 ms = short");
    hyb_btn_poll(&k, true, 3000, &w);
    CHECK(hyb_btn_poll(&k, false, 3501, &w) == HYB_BTN_RELEASE_100, "501 ms = nothing (wake only)");
    hyb_btn_poll(&k, true, 4000, &w);
    CHECK(hyb_btn_poll(&k, true, 5999, &w) == HYB_BTN_NONE, "1999 ms held: nothing yet");
    CHECK(hyb_btn_poll(&k, true, 6000, &w) == HYB_BTN_LONG, "2000 ms held: long while held");
    CHECK(hyb_btn_poll(&k, true, 7000, &w) == HYB_BTN_NONE && hyb_btn_poll(&k, false, 7100, &w) == HYB_BTN_NONE,
          "release after long ignored");

    /* OFF button in ms (8.4) */
    hyb_offbtn_t o;
    hyb_offbtn_start(&o);
    CHECK(hyb_offbtn_poll(&o, &HYB_OFFBTN_MS, true, 0) == HYB_OFFBTN_NONE && o.state == HYB_OFF_WAIT_RELEASE,
          "waits for the release after entering OFF");
    hyb_offbtn_poll(&o, &HYB_OFFBTN_MS, false, 100);
    hyb_offbtn_poll(&o, &HYB_OFFBTN_MS, true, 200);
    hyb_offbtn_poll(&o, &HYB_OFFBTN_MS, true, 1199);
    CHECK(!o.led0, "led0 off before 1 s");
    hyb_offbtn_poll(&o, &HYB_OFFBTN_MS, true, 1200);
    CHECK(o.led0, "led0 on at 1 s");
    CHECK(hyb_offbtn_poll(&o, &HYB_OFFBTN_MS, false, 1700) == HYB_OFFBTN_WAKE && !o.led0, "v26 1.5 s: wake");
    hyb_offbtn_poll(&o, &HYB_OFFBTN_MS, true, 2000);
    CHECK(hyb_offbtn_poll(&o, &HYB_OFFBTN_MS, false, 2900) == HYB_OFFBTN_NONE, "0.9 s: nothing");

    /* OFF button in LPTIM ticks (9.3): vectors 22-23 */
    hyb_offbtn_start(&o);
    o.state = HYB_OFF_IDLE;
    hyb_offbtn_poll(&o, &HYB_OFFBTN_TICKS, true, 10);
    hyb_offbtn_poll(&o, &HYB_OFFBTN_TICKS, true, 10 + 288);
    CHECK(!o.led0, "v22 led0 off at 288");
    hyb_offbtn_poll(&o, &HYB_OFFBTN_TICKS, true, 10 + 289);
    CHECK(o.led0, "v22 led0 on at 289");
    CHECK(hyb_offbtn_poll(&o, &HYB_OFFBTN_TICKS, false, 10 + 500) == HYB_OFFBTN_WAKE, "v22 wake on release");
    o.state = HYB_OFF_IDLE;
    hyb_offbtn_poll(&o, &HYB_OFFBTN_TICKS, true, 0);
    hyb_offbtn_poll(&o, &HYB_OFFBTN_TICKS, true, 289);
    CHECK(o.led0, "v23 led0 on at 289");
    hyb_offbtn_poll(&o, &HYB_OFFBTN_TICKS, true, 2889);
    CHECK(o.led0 && !o.orange, "v23 still led0 at 2889");
    hyb_offbtn_poll(&o, &HYB_OFFBTN_TICKS, true, 2890);
    CHECK(!o.led0 && o.orange, "v23 led0 off, orange on at 2890");
    CHECK(hyb_offbtn_poll(&o, &HYB_OFFBTN_TICKS, false, 3000) == HYB_OFFBTN_NONE && o.orange,
          "v23 released at 3000: orange keeps its 867 ticks");
    CHECK(hyb_offbtn_poll(&o, &HYB_OFFBTN_TICKS, false, 2890 + 866) == HYB_OFFBTN_NONE && o.orange, "orange 866");
    CHECK(hyb_offbtn_poll(&o, &HYB_OFFBTN_TICKS, false, 2890 + 867) == HYB_OFFBTN_RETRY && !o.orange,
          "v23 back to STOP without wake after 867 ticks");

    /* LED overrides (10) */
    hyb_led_in_t in;
    bool on;
    memset(&in, 0, sizeof in);
    in.flags = 0x0F;
    in.level = 100;
    CHECK(!hyb_led_override(&in, 0, &on) && !hyb_led_override(&in, 1, &on), "nothing to override");
    CHECK(hyb_led_period(&in) == 250, "period 250");
    in.batt_display = true;
    in.batt_display_start = 1000;
    in.level = 15;
    in.on_battery = true;
    pin_pb7 = false;
    unsigned seen = 0;
    for (uint32_t t = 1000; t < 5000; t += 10) {
        in.now = t;
        bool v;
        CHECK(hyb_led_override(&in, 1, &v), "battery display overrides orange");
        if (v && (t - 1000) % 400 == 0) {
            seen++;
        }
    }
    CHECK(seen == 3, "level 15: 3 blinks (%u)", seen);
    in.now = 1000;
    CHECK(!hyb_led_override(&in, 0, &on), "battery display leaves blue");
    CHECK(hyb_led_period(&in) == 50, "animation: 50 ms");
    in.now = 5000;
    CHECK(hyb_led_override(&in, 1, &on), "window over: low battery takes over");
    in.batt_display = false;
    in.now = 30000 * 3 + 100;
    CHECK(hyb_led_override(&in, 1, &on) && on, "level 15 flash at 0 ms of 30 s");
    in.now = 30000 * 3 + 200;
    CHECK(hyb_led_override(&in, 1, &on) && !on, "level 15 flash 150 ms");
    in.level = 5;
    in.now = 15000 * 2 + 450;
    CHECK(hyb_led_override(&in, 1, &on) && on, "level 5 second flash at 400 ms");
    in.now = 15000 * 2 + 300;
    CHECK(hyb_led_override(&in, 1, &on) && !on, "level 5 gap");
    in.flags = 0x0D; /* low-battery warning off */
    CHECK(!hyb_led_override(&in, 1, &on), "flag bit 1 off: no warning");
    in.flags = 0x0F;
    in.level = 100;
    in.on_battery = false;
    in.pairing = true;
    in.now = 100;
    CHECK(hyb_led_override(&in, 0, &on) && on, "pairing 500 ms on");
    in.now = 300;
    CHECK(hyb_led_override(&in, 0, &on) && !on, "pairing 500 ms off");
    in.pairing_active = true;
    in.now = 130;
    CHECK(hyb_led_override(&in, 0, &on) && !on, "advertising 250 ms");
    in.pairing = in.pairing_active = false;
    in.profile_display = true;
    in.profile_display_start = 0;
    in.profile_slot = 3;
    unsigned pb = 0;
    for (uint32_t t = 0; t < 3000; t += 400) {
        in.now = t;
        pb += hyb_led_override(&in, 0, &on) && on;
    }
    CHECK(pb == 4, "v13 profile 3: 4 blinks (%u)", pb);
    in.critical = true;
    in.on_battery = true;
    CHECK(hyb_led_override(&in, 1, &on) && on && hyb_led_override(&in, 0, &on) && !on, "v27 critical: orange");
    in.flags = 0;
    CHECK(hyb_led_override(&in, 1, &on) && on, "critical ignores the flags");
    in.critical = false;
    in.sleeping = true;
    in.profile_display = false;
    CHECK(hyb_led_override(&in, 0, &on) && !on && hyb_led_period(&in) == 1000, "sleeping: off, 1000 ms");
    in.off_in_progress = true;
    CHECK(hyb_led_override(&in, 1, &on) && on && hyb_led_override(&in, 0, &on) && !on, "power-off: orange");
    in.off = true;
    in.off_led0 = true;
    CHECK(hyb_led_override(&in, 0, &on) && on && hyb_led_override(&in, 1, &on) && !on && hyb_led_period(&in) == 50,
          "OFF: release-to-wake led0, period 50");
    pin_pb7 = true;
}

/* ============================================================================================================ */
/* 3. Settings writer                                                                                           */
/* ============================================================================================================ */

#if !defined(IKAROSU_VARIANT_RECOVERY)
static void snap(settings_t *o) { *o = g_settings; }
static const settings_writer_io_t io = {eeprom_word_read, eeprom_word_write, snap};

static void test_writer(void)
{
    settings_writer_t w;
    uint8_t want[SETTINGS_RECORD_SIZE];

    /* eeprom.md vector 4: fresh unit, profile 1 */
    memset(&w, 0, sizeof w);
    memset(ee, 0, sizeof ee);
    settings_defaults(&g_settings);
    CHECK(settings_record_set_last_profile(1), "profile 1 dirty");
    settings_writer_mark(&w, 0);
    ee_writes = 0;
    ee_fail_at = -1;
    for (T = 0; T < 499; T++) {
        settings_writer_service(&w, &io, T);
    }
    CHECK(ee_writes == 0, "nothing before 500 ms");
    for (; T < 2000 && settings_writer_service(&w, &io, T); T++) {
    }
    CHECK(w.saves == 1 && !w.active, "saved once");
    CHECK(seq_eq(ee, "45 4A 4B 48 02 4B 55 15"), "eeprom vector 4 header + CRC 0x1555");
    CHECK(seq_eq(&ee[308], "00 05 EE 02 19 00 19 00 32 00 84 16 0F 89 64 00 00 0F 32 50 28 0A 12 03 C0 9F 3E A6"),
          "eeprom vector 4 tail");
    int gaps_ok = 1;
    for (int i = 1; i < ee_writes && i < 200; i++) {
        gaps_ok &= ee_times[i] - ee_times[i - 1] >= 1u;
    }
    CHECK(gaps_ok, ">= 1 ms between written words");
    CHECK(ee_writes == 84, "a blank area: every non-zero word written (%d)", ee_writes);
    CHECK(ee_addrs[0] == 0u && ee_addrs[83] == 4u * SETTINGS_RECORD_CRC_WORD,
          "magic first, CRC word last (%u, %u)", (unsigned)ee_addrs[0], (unsigned)ee_addrs[83]);

    /* Profile 0: only the differing words */
    settings_record_set_last_profile(0);
    settings_writer_mark(&w, T);
    ee_writes = 0;
    for (uint32_t e = T + 3000; T < e; T++) {
        settings_writer_service(&w, &io, T);
    }
    settings_record_build(&g_settings, want);
    CHECK(memcmp(ee, want, sizeof want) == 0 && want[335] == 0x86 && ee[6] == 0x37 && ee[7] == 0x31,
          "profile 0 record, CRC 0x3137");
    CHECK(ee_writes == 2, "equal words skipped (%d writes)", ee_writes);
    CHECK(ee_addrs[0] == 332u && ee_addrs[1] == 4u * SETTINGS_RECORD_CRC_WORD,
          "profile change: data word, then the CRC word (%u, %u)", (unsigned)ee_addrs[0], (unsigned)ee_addrs[1]);

    /* Injected failure: relock, changed again, retry 500 ms later */
    settings_record_set_last_profile(2);
    settings_writer_mark(&w, T);
    ee_writes = 0;
    ee_fail_at = 0;
    uint32_t fail_t = 0;
    for (uint32_t e = T + 600; T < e; T++) {
        settings_writer_service(&w, &io, T);
        if (w.failures && !fail_t) {
            fail_t = T;
        }
    }
    CHECK(w.failures == 1 && w.dirty && !w.active, "failure marks the record changed again");
    ee_fail_at = -1;
    uint32_t done_t = 0;
    for (uint32_t e = T + 2000; T < e; T++) {
        bool busy = settings_writer_service(&w, &io, T);
        if (!busy && !done_t) {
            done_t = T;
        }
    }
    settings_record_build(&g_settings, want);
    CHECK(memcmp(ee, want, sizeof want) == 0, "retry completes the record");
    CHECK(done_t - fail_t >= 500, "retry 500 ms after the failure");

    /* Failure in the middle (the CRC word written last), then retry */
    settings_record_set_last_profile(3);
    settings_writer_mark(&w, T);
    ee_writes = 0;
    ee_fail_at = 1;
    for (uint32_t e = T + 3000; T < e; T++) {
        settings_writer_service(&w, &io, T);
    }
    settings_record_build(&g_settings, want);
    CHECK(w.failures == 2 && memcmp(ee, want, sizeof want) == 0, "mid-save failure recovered");
    ee_fail_at = -1;

    /* Writable check: an ANSI record is never written; a foreign non-zero area neither */
    memset(ee, 0, sizeof ee);
    ee[0] = 0x45; ee[1] = 0x43; ee[2] = 0x4B; ee[3] = 0x48; /* 0x484B4345 */
    settings_writer_mark(&w, T);
    ee_writes = 0;
    for (uint32_t e = T + 1000; T < e; T++) {
        settings_writer_service(&w, &io, T);
    }
    CHECK(ee_writes == 0 && w.dropped == 1, "ANSI record never written");
    memset(ee, 0, sizeof ee);
    ee[100] = 1;
    settings_writer_mark(&w, T);
    for (uint32_t e = T + 1000; T < e; T++) {
        settings_writer_service(&w, &io, T);
    }
    CHECK(ee_writes == 0 && w.dropped == 2, "zero magic with data: never written");
    /* A record whose version byte was damaged (JIS magic, version != 2, curve bytes set) is rewritten whole by
     * the next profile save, with a valid CRC (eeprom.md writable check, decided 2026-12-01; QUESTIONS.md H8). */
    memset(ee, 0, sizeof ee);
    settings_record_build(&g_settings, ee);
    ee[4] = 0xEE;
    ee[6] ^= 0x5A; /* the CRC no longer matches either */
    {
        settings_t chk;
        CHECK(!settings_parse(&chk, ee), "damaged record fails the load check");
    }
    unsigned dropped = w.dropped;
    settings_record_set_last_profile((uint8_t)((g_settings.last_profile + 1u) & 3u));
    settings_writer_mark(&w, T);
    ee_writes = 0;
    for (uint32_t e = T + 1000; T < e; T++) {
        settings_writer_service(&w, &io, T);
    }
    settings_record_build(&g_settings, want);
    CHECK(w.dropped == dropped && ee_writes > 0 && memcmp(ee, want, sizeof want) == 0,
          "damaged version byte: rewritten whole by the next profile save");
    {
        settings_t chk;
        uint16_t crc = (uint16_t)(ee[6] | (ee[7] << 8));
        CHECK(ee[4] == 2 && crc == settings_crc16(ee + 8, SETTINGS_RECORD_SIZE - 8) && settings_parse(&chk, ee) &&
                  chk.last_profile == g_settings.last_profile,
              "rewritten record: version 2, valid CRC, loads with the saved profile");
    }

    /* A change during a save: a second save follows */
    memset(ee, 0, sizeof ee);
    settings_record_set_last_profile(1);
    settings_writer_mark(&w, T);
    for (uint32_t e = T + 520; T < e; T++) {
        settings_writer_service(&w, &io, T);
    }
    CHECK(w.active, "save in progress");
    settings_record_set_last_profile(2);
    settings_writer_mark(&w, T);
    for (uint32_t e = T + 3000; T < e; T++) {
        settings_writer_service(&w, &io, T);
    }
    settings_record_build(&g_settings, want);
    CHECK(memcmp(ee, want, sizeof want) == 0 && want[335] == (0x80 | 0x06 | (2 << 5)), "latest change saved");
}
#endif

/* ============================================================================================================ */
/* 4. hybrid_task.c with a simulated radio                                                                      */
/* ============================================================================================================ */

/* Reset with the given power source and stored output choice (hybrid.md 4, settings record byte 321 bit 5). */
static void boot_out(bool battery, bool out_bt)
{
    memset(&R, 0, sizeof R);
    R.connected = -1;
    attn_pending = attn_count = 0;
    pin_bat = battery;
    pin_btn = false;
    pin_pb9 = pin_pb8 = pin_pb7 = true;
    clock_switches = 0;
    clock_battery = false;
    stop_calls = 0;
    stop_result = false;
    timer_stops = timer_rearms = sensor_offs = sensor_ons = publishes = usb_reports = 0;
    notified = 0;
    T = 100000;
    settings_defaults(&g_settings);
    g_settings.output_bt = out_bt;
    memset(ee, 0, sizeof ee);
    ee_writes = 0;
    ee_fail_at = -1;
    scan_hook_task_start();
}

/* Most scenarios: on battery the user has chosen Bluetooth, on USB power USB. */
static void boot(bool battery) { boot_out(battery, battery); }

static bool pass(void)
{
    T += 1;
    radio_run();
#if !defined(IKAROSU_VARIANT_RECOVERY)
    settings_save_service(T); /* the USB task's pass */
#endif
    return scan_hook_power_service();
}

static void passes(unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        pass();
    }
}

static bool radio_got(const char *hex)
{
    for (int i = 0; i < R.nlog; i++) {
        if (seq_eq(R.log[i], hex)) {
            return true;
        }
    }
    return false;
}

static void test_task(void)
{
    /* Boot on battery with the output choice Bluetooth: clock to 4 MHz, automatic select of profile 0 after hello
     * (vector 3) */
    boot(true);
    CHECK(pass() && clock_switches == 1 && clock_battery, "boot on battery: 4 MHz");
    CHECK(output_is_bluetooth() && output_on_battery(), "battery: output Bluetooth");
    CHECK(attn_count == 0, "silent radio: no attention pulse");
    CHECK(!g_link.hello, "no hello yet");
    R.alive = true;
    R.connect_on_select = true;
    R.disconnect_on_idle = true;
    passes(20);
    CHECK(g_link.hello && R.selects == 1 && R.last_select == 0 && attn_count >= 1, "v3 automatic select 0");
    CHECK(g_link.active_slot == 0 && g_link.req == LINK_REQ_NONE, "connected to 0");
    CHECK(radio_got("01 00 00 00 00 00 00 00") && radio_got("02 00 00 00 00 00 00 00"), "released packets sent");
    passes(20);
    CHECK(R.selects == 1, "selection no longer due");

    /* Keys over Bluetooth (vectors 4-5), not USB */
    kb_report_t kr;
    memset(&kr, 0, sizeof kr);
    kr.mods = 0x02;
    kr.slots[0] = 0x04;
    report_keyboard(&kr);
    report_consumer(0x0E9);
    passes(10);
    CHECK(radio_got("01 02 04 00 00 00 00 00") && radio_got("02 20 00 00 00 00 00 00") && usb_reports == 0,
          "v4/v5 over the radio");

    /* Battery report ~3 s after reset at 100 (vector 15 for PB8 low) */
    passes(3500);
    CHECK(R.batteries >= 1 && R.last_battery == 100, "battery 100 reported");
    pin_pb8 = false;
    passes(3500);
    CHECK(R.last_battery == 5, "v15 PB8 low for 3 s: 5");
    pin_pb8 = true;
    passes(3500);

    /* Vector 10: key 0x7E04 selects profile 2; settings dirty -> saved 500 ms later (main) */
    int sel = R.selects;
    output_bluetooth_key(0x7E04);
    CHECK(g_link.req == LINK_REQ_SELECT && link_display_active(&g_link, T), "v10 select pending, display");
    passes(30);
    CHECK(R.selects == sel + 1 && R.last_select == 2 && g_settings.last_profile == 2 && g_link.active_slot == 2,
          "v10 profile 2");
    passes(800);
#if !defined(IKAROSU_VARIANT_RECOVERY)
    CHECK(ee[335] == (0x80 | 0x06 | (2 << 5)) && settings_crc16(&ee[8], 328) == (uint16_t)(ee[6] | ee[7] << 8),
          "main: record saved with profile 2");
#else
    CHECK(ee_writes == 0, "recovery: the record is never written");
#endif

    /* Vector 11: 0x7E0D pairs the connected profile */
    output_bluetooth_key(0x7E0D);
    CHECK(g_link.pairing, "pairing on (LED 0 blinks 500 ms)");
    bool on;
    CHECK(output_led_override(0, (T / 500) * 500 + 10, &on) && on, "pairing blink");
    passes(30);
    CHECK(R.pairs == 1 && R.last_pair == 2 && g_link.pairing_active, "v11 pair 2, advertising");
    R.connected = 2;
    radio_notify(0x23);
    passes(5);
    CHECK(g_link.active_slot == 2 && !g_link.pairing, "reconnected");

    /* 0x7E0F: next profile */
    output_bluetooth_key(0x7E0F);
    passes(30);
    CHECK(R.last_select == 3 && g_settings.last_profile == 3, "next profile = 3");

    /* Vector 20 (revised 2026-12-01): USB plugged with the output choice Bluetooth: output and connection stay */
    int idles = R.idles;
    pin_bat = false;
    passes(30);
    CHECK(!clock_battery && output_is_bluetooth(), "v20 USB power: 32 MHz, output stays Bluetooth");
    CHECK(R.idles == idles && R.connected == 3 && g_link.active_slot == 3, "v20 no idle, the connection stays up");
    int u2 = usb_reports;
    report_keyboard(&kr);
    passes(5);
    CHECK(usb_reports == u2, "v20 keys still go to the radio on USB power");

    /* Toggle from Bluetooth (4 step 2): released, idle, output choice USB */
    output_bluetooth_key(0x7E10);
    CHECK(!output_is_bluetooth(), "toggle -> USB");
    passes(30);
    CHECK(R.idles == idles + 1 && R.connected == -1, "toggle to USB: idle requested");

    /* Toggle from USB (4 step 3): needs hello; select of the last-used profile */
    output_bluetooth_key(0x7E10);
    CHECK(output_is_bluetooth() && g_link.req == LINK_REQ_SELECT && g_link.req_slot == 3, "toggle -> Bluetooth");
    passes(30);
    CHECK(g_link.active_slot == 3, "connected 3");
    int u1 = usb_reports;
    report_keyboard(&kr);
    passes(5);
    CHECK(usb_reports == u1, "output Bluetooth: keys go to the radio");
    idles = R.idles;
    output_toggle(); /* 0x7E11 path */
    CHECK(!output_is_bluetooth(), "toggle back -> USB");
    passes(30);
    CHECK(R.idles == idles + 1, "idle requested on toggle back");
    int u0 = usb_reports;
    report_keyboard(&kr);
    CHECK(usb_reports == u0 + 1, "keys to USB");
    int sels = R.selects;
    output_toggle(); /* 0x7E11 with output USB: never sets Bluetooth */
    passes(30);
    CHECK(!output_is_bluetooth() && R.selects == sels && g_link.req == LINK_REQ_NONE, "0x7E11 with USB: nothing");

    /* Selecting a profile on USB power switches output to Bluetooth (5.5 step 2); survives replug */
    output_bluetooth_key(0x7E02);
    CHECK(output_is_bluetooth(), "select on USB -> Bluetooth");
    passes(30);
    pin_bat = true;
    passes(5);
    pin_bat = false;
    passes(5);
    CHECK(output_is_bluetooth(), "the output choice survives unplug/replug");
    output_toggle();
    passes(30);

    /* Vector 24: short press shows the profile */
    pin_btn = true;
    passes(300);
    pin_btn = false;
    pass();
    CHECK(link_display_active(&g_link, T) && g_link.display_slot == 0, "v24 short press: profile display");

    /* Vector 25: long press on USB power: power-off procedure, then USB soft-OFF */
    pin_btn = true;
    pass();
    passes(1998);
    CHECK(output_hybrid_powered(), "not yet off at 1998 ms");
    uint32_t t0 = T;
    pass();
    pass();
    CHECK(!output_hybrid_powered() && T - t0 >= 1500, "v25 OFF after >= 1500 ms of idle exchange");
    CHECK(publishes >= 1 && sensor_off_all && hyb_wake_armed && timer_stops >= 1, "OFF entry: released, all off");
    CHECK(output_led_period_ms() == 50, "OFF: 50 ms LED period");
    CHECK(stop_calls == 0, "soft-OFF, not STOP");

    /* Vector 26: soft-OFF, button held 1.5 s then released: wake */
    for (int i = 0; i < 10; i++) {
        pass(); /* still held: the press that caused OFF */
    }
    pin_btn = false;
    pass();
    pin_btn = true;
    for (int i = 0; i < 25; i++) {
        pass();
    }
    CHECK(output_led_override(0, T, &on) && on, "release-to-wake LED after 1 s");
    pin_btn = false;
    int rearms = timer_rearms;
    pass();
    CHECK(output_hybrid_powered() && timer_rearms == rearms + 1 && !hyb_wake_armed, "v26 wake, scanning restarts");
    CHECK(g_link.hello, "hello kept");

    /* Soft-OFF, held >= 10 s: warning, no wake, idle retry */
    output_bluetooth_key(0x7E0B);
    passes(3100);
    CHECK(!output_hybrid_powered(), "0x7E0B: OFF");
    pin_btn = true;
    for (int i = 0; i < 205; i++) {
        pass();
    }
    CHECK(output_led_override(1, T, &on) && on, "10 s: orange warning");
    pin_btn = false;
    for (int i = 0; i < 80; i++) {
        pass();
    }
    CHECK(!output_hybrid_powered(), "no wake after the warning");

    /* Unplug while in soft-OFF: STOP; replug while OFF from battery: reset (vector 21) */
    pin_bat = true;
    pass();
    CHECK(stop_calls == 1 && !stop_deep, "soft-OFF + unplug: STOP");
    pin_bat = false;
    reset_armed = 1;
    resets = 0;
    if (!setjmp(reset_jmp)) {
        pass();
    }
    reset_armed = 0;
    CHECK(resets == 1, "v21 USB power while OFF from battery: reset");

    /* Vector 14: power-off on battery while connected */
    boot(true);
    R.alive = R.connect_on_select = R.disconnect_on_idle = true;
    passes(50);
    CHECK(g_link.active_slot == 0, "connected");
    idles = R.idles;
    t0 = T;
    output_bluetooth_key(0x7E0B);
    CHECK(output_led_override(1, T, &on) && on, "power-off in progress: orange");
    pass();
    CHECK(R.idles == idles + 1 && R.connected == -1, "v14 idle follow-up 10 00, disconnected");
    CHECK(T - t0 >= 1500 && !output_hybrid_powered(), "v14 >= 1500 ms then OFF");
    pass();
    CHECK(stop_calls == 1 && !stop_deep, "v14 OFF on battery: STOP");
    /* STOP returned without wake: idle retry, then STOP again */
    pass();
    CHECK(stop_calls == 2, "STOP again after the idle retry");
    /* Vector 22: STOP wake */
    stop_result = true;
    pass();
    CHECK(output_hybrid_powered() && stop_calls == 3, "v22 wake from STOP");
    passes(30);
    CHECK(R.selects >= 2 && g_link.active_slot == 0, "v22 automatic select due after wake");

    /* USB plugged during a battery power-off procedure: aborted (14) */
    output_bluetooth_key(0x7E0B);
    usb_plug_at = T + 200;
    pass();
    CHECK(output_hybrid_powered() && stop_calls == 3, "power-off aborted by USB power");
    pin_bat = true;
    passes(5);

    /* Deep OFF asked on USB power: ignored */
    pin_bat = false;
    passes(5);
    /* (only critical battery asks for deep; it needs battery) */

    /* Vector 27: critical battery */
    boot(true);
    R.alive = R.connect_on_select = true;
    passes(50);
    pin_pb9 = false;
    pass();
    CHECK(output_led_override(1, T, &on) && on && output_led_override(0, T, &on) && !on, "v27 orange steady");
    CHECK(publishes >= 1 && timer_stops >= 1 && hyb_wake_armed, "v27 scanning stopped at once");
    /* a short press is ignored */
    pin_btn = true;
    pass();
    T += 300;
    pin_btn = false;
    pass();
    CHECK(output_hybrid_powered() && stop_calls == 0, "short press ignored while critical");
    /* recovers when the level comes back */
    pin_pb9 = true;
    pass();
    CHECK(timer_rearms >= 1 && !hyb_wake_armed, "critical ended: scanning resumes");
    pin_pb9 = false;
    uint32_t c0 = T;
    while (stop_calls == 0 && T - c0 < 200000u) {
        pass();
    }
    CHECK(stop_calls == 1 && stop_deep && T - c0 >= 180000u, "v27 deep OFF at 180 s (%u ms)", (unsigned)(T - c0));

    /* Long press while critical: deep OFF at once */
    boot(true);
    passes(5);
    pin_pb9 = false;
    pass();
    pin_btn = true;
    c0 = T;
    while (stop_calls == 0 && T - c0 < 20000u) {
        pass();
    }
    CHECK(stop_calls == 1 && stop_deep && T - c0 < 10000u, "long press while critical: deep OFF");
    pin_btn = false;

    /* Radio silent (14): requests refused, toggle does nothing, no pulses */
    boot(false);
    passes(10);
    output_bluetooth_key(0x7E03);
    output_bluetooth_key(0x7E10);
    passes(10);
    CHECK(!output_is_bluetooth() && g_link.req == LINK_REQ_NONE && attn_count == 0, "silent radio: nothing");

    /* Sleep request without matrix wake = power OFF */
    output_bluetooth_key(0x7E0C);
    passes(3100);
    CHECK(!output_hybrid_powered(), "0x7E0C without matrix wake: OFF");

    /* With matrix wake (from an old record): sleep, woken by the button */
    boot(false);
    g_settings.matrix_wake = true;
    R.alive = true;
    passes(10);
    output_bluetooth_key(0x7E0C);
    pass();
    pass();
    CHECK(output_hybrid_powered() && hyb_wake_armed && output_led_period_ms() == 1000, "asleep");
    pin_btn = true;
    pass();
    pass();
    T += 150;
    pin_btn = false;
    pass();
    pass();
    CHECK(!hyb_wake_armed, "button >= 100 ms wakes");
    /* a radio "connected" while asleep wakes; one from before the sleep doesn't */
    R.connect_on_select = true;
    output_bluetooth_key(0x7E02);
    passes(30);
    CHECK(g_link.active_slot == 0 && g_link.link_wake, "connected while awake");
    output_bluetooth_key(0x7E0C);
    passes(3);
    CHECK(hyb_wake_armed, "asleep despite the earlier connect");
    radio_notify(0x13);
    passes(3);
    CHECK(!hyb_wake_armed, "connected while asleep: wake");

    /* Battery display key */
    output_bluetooth_key(0x7E0A);
    CHECK(output_led_period_ms() == 50, "battery display animates");
}


/* ============================================================================================================ */
/* 5. The radio record (usb.md 7.5 sub 0x05) and the attention-pulse timing (hybrid.md 5.6)                    */
/* ============================================================================================================ */

static bool rrec_sealed(void) { return rrec.crc == rrec_crc16((const uint8_t *)&rrec, RREC_CRC_LEN); }

static unsigned ring_count(const uint8_t o[56], uint8_t code)
{
    unsigned n = 0;
    for (unsigned i = 0; i < 8; i++) {
        n += o[32 + 3 * i] == code;
    }
    return n;
}

static uint8_t ring_last(const uint8_t o[56]) { return o[32 + 21]; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)le16(p) | (uint32_t)le16(p + 2) << 16; }

static void test_record(void)
{
    uint8_t o[56];
    CHECK(rrec_crc16((const uint8_t *)"123456789", 9) == 0x29B1, "CRC-16/CCITT-FALSE check value 0x29B1");
    uint8_t buf[300];
    for (unsigned i = 0; i < sizeof buf; i++) {
        buf[i] = (uint8_t)(i * 37u + 5u);
    }
    CHECK(rrec_crc16(buf, sizeof buf) == settings_crc16(buf, sizeof buf), "nibble-table CRC = the bitwise one");

    /* Cold boot over garbage: cleared, nothing counted */
    T = 1000;
    memset(&rrec, 0xA5, sizeof rrec);
    rrec_power = 0;
    rrec_output = 0;
    rrec_boot(0x0C000000u, T);
    rrec_read(o, T);
    bool zero = true;
    for (unsigned i = 4; i < 56; i++) {
        zero &= i == 28 || i == 30 || i == 31 || o[i] == 0;
    }
    CHECK(o[0] == 1 && o[1] == 0 && o[2] == RREC_HW_POR && o[3] == 0 && o[28] == 0xFF && le16(o + 30) == 0xFFFF && zero,
          "bad record at boot: cleared (version 1, cause POR, profile none, no events)");
    CHECK(rrec_sealed() && rrec.magic == RREC_MAGIC, "sealed after boot");

    /* Layout, byte-exact (usb.md 7.5 table) */
    rrec_rx_byte(T - 258u);
    rrec.d.rx_bytes = 0x04030201u;
    rrec.d.exchanges = 0x0A09;
    rrec.d.pulses = 0x0C0B;
    rrec.d.suppressed = 0x0E0D;
    rrec.d.timeouts = 0x100F;
    rrec.d.spi_errors = 0x1211;
    rrec.d.overflows = 0x1413;
    rrec.d.queued = 0x1615;
    rrec.d.fetched = 0x1817;
    rrec.d.last_cmd = 0x19;
    rrec.d.last_notify = 0x1A;
    rrec.d.link_state = 0x1B;
    rrec.d.profile = 0x1D;
    rrec.d.flags = 0x1E;
    for (unsigned i = 0; i < 10; i++) {
        rrec_event((uint8_t)(20 + i), 0x31002u + i); /* 17-bit time: only the low 16 bits are kept */
    }
    rrec.d.resets = 0x31;
    rrec.d.cause = 0x32;
    rrec.d.power = 0x33;
    rrec.d.output = 0x1C; /* power and output are copied at each event: set after them */
    rrec_read(o, T);
    static const uint8_t head[32] = {0x01, 0x31, 0x32, 0x33, 0x01, 0x02, 0x03, 0x04, 0x09, 0x0A, 0x0B, 0x0C, 0x0D,
                                     0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A,
                                     0x1B, 0x1C, 0x1D, 0x1E, 0x02, 0x01};
    bool ring = true;
    for (unsigned k = 0; k < 8; k++) {
        ring &= o[32 + 3 * k] == 22 + k && o[33 + 3 * k] == 0x04 + k && o[34 + 3 * k] == 0x10;
    }
    CHECK(!memcmp(o, head, 32), "layout: bytes 0-31 at their offsets, little-endian, 258 ms since the last byte");
    CHECK(ring, "layout: the last 8 of 10 events, oldest first, code + u16 ms (wrapping)");

    /* Saturation */
    rrec.d.pulses = 0xFFFE;
    RREC_INC16(pulses);
    RREC_INC16(pulses);
    rrec.d.rx_bytes = 0xFFFFFFFEu;
    rrec_rx_byte(T);
    rrec_rx_byte(T);
    rrec_read(o, T + 70000u);
    CHECK(rrec.d.pulses == 0xFFFF && le32(o + 4) == 0xFFFFFFFFu && le16(o + 30) == 0xFFFF,
          "saturating: u16 counter, u32 bytes, ms since the last byte");

    /* Sealing from the task: not before 10 ms after the last seal, every 1000 ms regardless */
    rrec_seal(T);
    rrec.d.timeouts = 3;
    rrec_mark();
    rrec_service(T + 5u);
    CHECK(!rrec_sealed(), "written 5 ms after the last seal: not resealed yet");
    rrec_service(T + 10u);
    CHECK(rrec_sealed() && !rrec_dirty, "resealed at 10 ms");
    rrec_rx_byte(T + 10u);
    rrec_seal(T + 10u);
    rrec_service(T + 900u);
    CHECK(rrec.d.ms_since_rx == 0, "clean: no reseal before 1000 ms");
    rrec_service(T + 1010u);
    CHECK(rrec_sealed() && rrec.d.ms_since_rx == 1000, "clean: resealed every 1000 ms with ms since the last byte");

    /* Reset cause codes (RCC_CSR bits 31-24) */
    static const struct { uint8_t f, prev, want; } hc[] = {
        {0x80, 0, RREC_HW_LPWR}, {0x40, 0, RREC_HW_WWDG}, {0x20, 0, RREC_HW_IWDG}, {0x10, 0, RREC_HW_SOFT},
        {0x08, 0, RREC_HW_POR},  {0x04, 0, RREC_HW_PIN},  {0x02, 0, RREC_HW_OBL},  {0x01, 0, RREC_HW_FW},
        {0x00, 0, RREC_HW_NONE}, {0x14, 0, RREC_HW_SOFT}, {0x0C, 0, RREC_HW_POR},  {0x3C, 0x1C, RREC_HW_IWDG},
        {0x1C, 0x0C, RREC_HW_SOFT}, {0x1C, 0x1C, RREC_HW_SOFT},
    };
    bool hcok = true;
    for (unsigned i = 0; i < sizeof hc / sizeof hc[0]; i++) {
        hcok &= rrec_hw_cause(hc[i].f, hc[i].prev) == hc[i].want;
    }
    CHECK(hcok, "reset cause from RCC_CSR flags: priority, new flags first");

    /* Surviving a reset: .noinit kept (this global), .bss state of radio_record.c re-initialised by the boot */
    rrec_clear(T);
    rrec_power = 0;
    RREC_INC16(pulses);
    RREC_INC16(timeouts);
    rrec_event(RREC_EV_PULSE, T);
    rrec_rx_byte(T);
    rrec_pre_reset(PLATFORM_RESET_RADIO, T + 1234u);
    CHECK(rrec_sealed() && rrec.why == PLATFORM_RESET_RADIO && rrec.d.ms_since_rx == 1234, "pre-reset: why and ms sealed");
    T = 40;
    rrec_power = 1;
    rrec_boot(0x1C000000u, T); /* SFT new since the previous boot (POR + PIN) */
    rrec_read(o, T + 500u);
    CHECK(o[1] == 1 && o[2] == (RREC_HW_SOFT | PLATFORM_RESET_RADIO << 4) && o[3] == 0 && le16(o + 10) == 1 &&
              le16(o + 14) == 1 && le32(o + 4) == 1,
          "after a reset: resets survived 1, cause 0x34, counters kept, power as at the reset (USB)");
    CHECK(ring_last(o) == RREC_EV_RESET && le16(o + 54) == 40 && o[50] == RREC_EV_PULSE,
          "after a reset: event 14 at 40 ms after the pulse event");
    CHECK(le16(o + 30) == 1234, "no byte since the boot: ms since the last byte as at the reset");
    rrec_rx_byte(T + 100u);
    rrec_read(o, T + 600u);
    CHECK(le16(o + 30) == 500, "a byte since the boot: live value");
    /* a reset the firmware did not announce (sealed periodically): the hardware cause only */
    rrec_seal(T + 700u);
    rrec_boot(0x1C000000u, 0u);
    CHECK(rrec.d.resets == 2 && rrec.d.cause == RREC_HW_SOFT, "second reset, no reason given: cause 0x04");
    rrec.d.resets = 0xFF;
    rrec_seal(0);
    rrec_boot(0x1C000000u, 0u);
    CHECK(rrec.d.resets == 0xFF, "resets survived saturates at 255");

    /* Corrupted: cleared, counts nothing else */
    rrec.d.pulses ^= 1u; /* a write after the latest seal, then a reset no code path sealed */
    rrec_boot(0x3C000000u, 0u);
    rrec_read(o, 0);
    CHECK(o[1] == 0 && le16(o + 10) == 0 && ring_count(o, 0) == 8 && o[2] == RREC_HW_IWDG,
          "bad CRC at boot: cleared, no event, cause from the flags (IWDG new)");
    rrec.magic ^= 0x100u;
    rrec_seal(0);
    RREC_INC16(pulses);
    rrec_seal(0);
    rrec_boot(0x3C000000u, 0u);
    CHECK(rrec.d.pulses == 0 && rrec.d.resets == 0 && rrec.magic == RREC_MAGIC, "bad magic at boot: cleared");
    rrec.d.version = 2;
    rrec_seal(0);
    rrec_boot(0x3C000000u, 0u);
    CHECK(rrec.d.version == 1 && rrec.d.resets == 0, "other version at boot: cleared");

    /* Sub 0x03: cleared, the latest boot's cause kept */
    rrec.d.cause = 0x34;
    RREC_INC16(queued);
    rrec_event(RREC_EV_WAKE, 5);
    hyb_diag_radio_clear();
    hyb_diag_radio_record(o);
    CHECK(o[0] == 1 && o[2] == 0x34 && le16(o + 20) == 0 && ring_count(o, 0) == 8 && rrec_sealed(),
          "sub 0x03 clear: zero, cause kept, sealed");
}

static void test_record_link(void)
{
    uint8_t o[16], r[56];
    T = 5000;
    link_fresh();
    rrec_clear(T);

    xfer((const uint8_t[]){0x01, 0, 0}, 3, o);
    rrec_read(r, T);
    CHECK(le32(r + 4) == 3 && r[24] == 0x01 && le16(r + 8) == 1 && r[26] == RREC_LINK_IDLE && (r[29] & RREC_F_HELLO),
          "hello: 3 bytes, last command 01, 1 exchange, link idle, hello flag");
    CHECK(r[50] == RREC_EV_HELLO && r[53] == RREC_EV_REPLY, "hello: events hello, reply complete");

    poll(o);
    rrec_read(r, T);
    CHECK(le32(r + 4) == 13 && le16(r + 8) == 2 && r[24] == 0x02 && r[50] == RREC_EV_COMMAND && r[53] == RREC_EV_REPLY &&
              le16(r + 22) == 0,
          "poll: 10 bytes, exchange 2, command + reply events, nothing fetched (current packet)");

    static const uint8_t none[6] = {0};
    uint8_t a[6] = {0x04};
    link_queue_keyboard(&g_link, 0, a);
    poll(o);
    rrec_read(r, T);
    CHECK(le16(r + 20) == 1 && le16(r + 22) == 1, "queued 1, fetched 1");
    for (int i = 0; i < 9; i++) {
        a[0] = (uint8_t)(4 + i);
        link_queue_keyboard(&g_link, 0, a);
    }
    rrec_read(r, T);
    CHECK(le16(r + 20) == 10 && le16(r + 18) == 1 && ring_count(r, RREC_EV_OVERFLOW) == 1,
          "9 packets without polls: queued 10, 1 overflow (resync) and its event");
    poll(o);
    poll(o);
    link_queue_consumer(&g_link, 0x0E9);
    link_queue_consumer(&g_link, 0);
    link_queue_keyboard(&g_link, 0, none);
    rrec_read(r, T);
    CHECK(le16(r + 22) == 3 && le16(r + 20) == 13, "fetched 3 (the two resync packets), queued 13 (consumer too)");

    xfer((const uint8_t[]){0x83, 0x13}, 2, NULL);
    rrec_read(r, T);
    CHECK(r[25] == 0x13 && r[28] == 1 && (r[29] & RREC_F_CONNECTED) && ring_last(r) == RREC_EV_NOTIFY && r[24] == 0x02,
          "notification 83 13: last notification, profile 1, connected, event 4 (0x83 not a command)");
    xfer((const uint8_t[]){0x83, 0x01}, 2, NULL);
    rrec_read(r, T);
    CHECK(r[25] == 0x01 && r[28] == 0xFF && !(r[29] & RREC_F_CONNECTED), "disconnected: profile none");

    xfer((const uint8_t[]){0x77}, 1, NULL);
    rrec_read(r, T);
    CHECK(r[24] == 0x77 && ring_last(r) == RREC_EV_COMMAND, "unknown command: recorded, no reply");

    link_spi_error(&g_link, T);
    rrec_read(r, T);
    CHECK(le16(r + 16) == 1 && ring_last(r) == RREC_EV_OVERRUN, "SPI overrun: counted, event 7");

    /* attention: a pulse when due, suppressed by the rate limit otherwise */
    link_request_profile(&g_link, 2, false, T);
    rrec_read(r, T);
    uint16_t p0 = le16(r + 10), s0 = le16(r + 12);
    CHECK(link_attention_take(&g_link, T) && !link_attention_take(&g_link, T + 1) && !link_attention_take(&g_link, T + 2),
          "attention: due, then rate-limited");
    rrec_read(r, T);
    CHECK(le16(r + 10) == p0 + 1 && le16(r + 12) == s0 + 2 && ring_last(r) == RREC_EV_PULSE,
          "pulse counted with its event, 2 suppressed");
    CHECK(r[26] == RREC_LINK_PENDING, "select pending: link state 2");
    poll(o);
    rrec_read(r, T);
    CHECK(r[26] == RREC_LINK_POLLED, "select polled: link state 3");
    xfer((const uint8_t[]){0x06, 0x00, 0x00}, 3, o);
    rrec_read(r, T);
    CHECK(r[26] == RREC_LINK_IDLE && r[24] == 0x06, "follow-up answered: link idle, last command 06");
    xfer((const uint8_t[]){0x02, 0x00}, 2, o); /* a poll cut short: reply still in progress */
    rrec_read(r, T);
    CHECK(r[26] == RREC_LINK_REPLY, "reply cut short: link state 4");
    link_fresh();
}

static void test_record_task(void)
{
    uint8_t r[56];
    /* first boot: a power-on, the RAM holds garbage */
    memset(&rrec, 0x5A, sizeof rrec);
    fake_csr = 0x0C000000u;
    boot(true);
    pass();
    hyb_diag_radio_record(r);
    CHECK(r[1] == 0 && r[2] == RREC_HW_POR && ring_count(r, 0) == 8, "first boot: cleared, cause POR");
    R.alive = R.connect_on_select = R.disconnect_on_idle = true;
    passes(30);
    hyb_diag_radio_record(r);
    CHECK(le32(r + 4) > 0 && le16(r + 8) >= 3 && le16(r + 10) >= 1 && r[25] == 0x03 && r[28] == 0 &&
              (r[29] & (RREC_F_CONNECTED | RREC_F_HELLO)) == (RREC_F_CONNECTED | RREC_F_HELLO) && r[27] == 1 && r[3] == 1,
          "battery: hello, select, connected to 0: bytes, exchanges, pulses, notification, output Bluetooth");
    CHECK(rrec_sealed(), "sealed by the scan pass");
    kb_report_t kr;
    memset(&kr, 0, sizeof kr);
    kr.slots[0] = 0x04;
    uint16_t q0 = rrec.d.queued, f0 = rrec.d.fetched;
    report_keyboard(&kr);
    passes(10);
    CHECK(rrec.d.queued == q0 + 1 && rrec.d.fetched == f0 + 1, "a key: queued and fetched");

    /* power source and output changes (the ring holds 8: checked right after the pass that saw them) */
    pin_bat = false;
    pass();
    hyb_diag_radio_record(r);
    CHECK(ring_count(r, RREC_EV_POWER) == 1 && ring_count(r, RREC_EV_OUTPUT) == 0 && r[27] == 1 && r[3] == 0,
          "USB plugged: power-source event only, output stays Bluetooth, power USB");
    passes(30);
    output_bluetooth_key(0x7E10);
    pass();
    hyb_diag_radio_record(r);
    CHECK(ring_count(r, RREC_EV_OUTPUT) == 1 && r[27] == 0, "toggle: output change to USB");
    passes(30);
    output_bluetooth_key(0x7E10);
    pass();
    hyb_diag_radio_record(r);
    CHECK(ring_count(r, RREC_EV_OUTPUT) >= 1 && r[27] == 1, "toggle: output change back to Bluetooth");
    passes(30);
    CHECK(g_link.req == LINK_REQ_NONE && g_link.active_slot <= 3u, "toggle to Bluetooth: last-used profile selected");

    /* power-off with a radio that stopped answering: drain and idle exchange time out */
    R.alive = false;
    uint16_t t0 = rrec.d.timeouts;
    report_keyboard(&kr);
    output_bluetooth_key(0x7E0B);
    pass();
    hyb_diag_radio_record(r);
    CHECK(!output_hybrid_powered() && le16(r + 14) == t0 + 2 && r[50] == RREC_EV_TIMEOUT && ring_last(r) == RREC_EV_OFF &&
              (r[29] & RREC_F_OFF) && ring_count(r, RREC_EV_PULSE) >= 5,
          "silent radio: drain and idle-exchange timeouts counted; pulses, the timeout, then OFF last");
    /* soft-OFF wake */
    passes(10);
    pin_btn = true;
    passes(25);
    pin_btn = false;
    pass();
    hyb_diag_radio_record(r);
    CHECK(output_hybrid_powered() && ring_count(r, RREC_EV_WAKE) == 1 && !(r[29] & RREC_F_OFF), "wake: event, OFF flag cleared");

    /* OFF on battery: STOP; USB power while OFF from battery: the firmware's reset; the record survives it */
    pin_bat = true;
    R.alive = true;
    passes(30);
    output_bluetooth_key(0x7E0B);
    pass();
    pass();
    CHECK(stop_calls >= 1, "STOP entered");
    hyb_diag_radio_record(r);
    CHECK((r[29] & (RREC_F_STOP_SEEN | RREC_F_OFF)) == (RREC_F_STOP_SEEN | RREC_F_OFF) && ring_count(r, RREC_EV_STOP) >= 1 &&
              rrec_sealed(),
          "STOP event, STOP-seen flag, sealed before STOP");
    uint16_t pulses = rrec.d.pulses;
    uint32_t bytes = rrec.d.rx_bytes;
    pin_bat = false;
    reset_armed = 1;
    resets = 0;
    if (!setjmp(reset_jmp)) {
        pass();
    }
    reset_armed = 0;
    CHECK(resets == 1 && reset_why == PLATFORM_RESET_USB_OFF && rrec_sealed() && rrec.why == PLATFORM_RESET_USB_OFF,
          "USB power while OFF from battery: reset with its reason, sealed");
    fake_csr = 0x1C000000u; /* SFT now set too */
    boot(false);
    hyb_diag_radio_record(r);
    CHECK(r[1] == 1 && r[2] == (RREC_HW_SOFT | PLATFORM_RESET_USB_OFF << 4) && le16(r + 10) == pulses &&
              le32(r + 4) == bytes && ring_last(r) == RREC_EV_RESET && ring_count(r, RREC_EV_STOP) >= 1,
          "after the reset: resets 1, cause 0x44, counters kept, reset event after STOP");
    CHECK((r[29] & RREC_F_OFF) && (r[29] & RREC_F_STOP_SEEN), "state bytes as at the reset until the next event");
    fake_csr = 0x0C000000u;

    /* corrupted while the MCU was reset (e.g. by code that does not seal): cleared at boot */
    rrec.d.queued ^= 0x40u;
    boot(false);
    hyb_diag_radio_record(r);
    CHECK(r[1] == 0 && le16(r + 10) == 0 && ring_count(r, 0) == 8, "corrupted record at boot: cleared");

    /* the radio-wake reset (8.5): asleep (matrix wake), an idle follow-up stuck in flight, a button wake */
    boot(false);
    g_settings.matrix_wake = true;
    R.alive = true;
    passes(10);
    output_bluetooth_key(0x7E0C);
    pass();
    pass();
    CHECK(hyb_wake_armed, "asleep");
    R.alive = false;
    g_link.req = LINK_REQ_IDLE;
    g_link.req_polled = true;
    uint16_t to = rrec.d.timeouts;
    reset_armed = 1;
    resets = 0;
    if (!setjmp(reset_jmp)) {
        pin_btn = true;
        pass();
        pass();
        T += 150;
        pin_btn = false;
        pass();
        pass();
    }
    reset_armed = 0;
    pin_btn = false;
    g_settings.matrix_wake = false;
    CHECK(resets == 1 && reset_why == PLATFORM_RESET_RADIO && rrec.d.timeouts == to + 1,
          "radio stuck at wake: timeout counted, reset with reason 3");
}

/* ============================================================================================================ */
/* 6. The request log (usb.md 7.5 sub 0x06)                                                                     */
/* ============================================================================================================ */

static uint8_t LG[58];

static void log_get(void) { hyb_diag_request_log(LG); }

/* Index of the first entry (event, arg) at or after `from`, oldest first; -1 if none. arg < 0: any. */
static int log_find(uint8_t ev, int arg, int from)
{
    for (int i = from < 0 ? 0 : from; i < LG[0]; i++) {
        if (LG[4 + 3 * i] == ev && (arg < 0 || LG[5 + 3 * i] == arg)) {
            return i;
        }
    }
    return -1;
}

static unsigned log_count(uint8_t ev, int arg)
{
    unsigned n = 0;
    for (int i = log_find(ev, arg, 0); i >= 0; i = log_find(ev, arg, i + 1)) {
        n++;
    }
    return n;
}

/* The entries from `from` on are exactly `seq` (pairs event, arg), in order. */
static bool log_seq_at(int from, const uint8_t *seq, int n)
{
    if (from < 0 || from + n > LG[0]) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (LG[4 + 3 * (from + i)] != seq[2 * i] || LG[5 + 3 * (from + i)] != seq[2 * i + 1]) {
            return false;
        }
    }
    return true;
}

static void test_reqlog_layout(void)
{
    T = 1000;
    memset(&rrec, 0x3C, sizeof rrec);
    rrec_boot(0x0C000000u, T);
    log_get();
    bool zero = true;
    for (unsigned i = 0; i < 58; i++) {
        zero &= LG[i] == 0;
    }
    CHECK(zero, "request log after a bad record at boot: all 58 bytes 0");

    /* 3 entries: in order, ms / 256 (u8, wrapping), the rest 0 */
    rlog_put(RLOG_KEY_PROFILE, 0x02, 0x00012345u);
    rlog_put(RLOG_QUEUED, 0x01, 0x000123FFu);
    rlog_refused(0x23, 0x00FFFFFFu);
    log_get();
    static const uint8_t want3[13] = {3, 0, 1, 0, 0x10, 0x02, 0x23, 0x20, 0x01, 0x23, 0x21, 0x23, 0xFF};
    zero = true;
    for (unsigned i = 13; i < 58; i++) {
        zero &= LG[i] == 0;
    }
    CHECK(!memcmp(LG, want3, 13) && zero, "layout: used, oldest, refused u16, entries event/arg/(ms/256), rest 0");

    /* 20 entries in an 18-entry ring: the last 18, oldest first; byte 1 = the oldest one's ring slot */
    rrec_clear(T);
    for (unsigned i = 0; i < 20; i++) {
        rlog_put((uint8_t)(0x40 + i), (uint8_t)i, 256u * (100u + i));
    }
    log_get();
    bool ring = LG[0] == 18 && LG[1] == 2 && le16(LG + 2) == 0;
    for (unsigned k = 0; k < 18; k++) {
        ring &= LG[4 + 3 * k] == 0x42 + k && LG[5 + 3 * k] == 2 + k && LG[6 + 3 * k] == 102 + k;
    }
    CHECK(ring, "ring: 20 entries -> the last 18 oldest first, oldest slot 2");
    for (unsigned i = 0; i < 17; i++) {
        rlog_put(0x50, (uint8_t)i, 0);
    }
    log_get();
    CHECK(LG[0] == 18 && LG[1] == 1 && LG[4] == 0x53 && LG[5] == 19 && LG[7] == 0x50 && LG[8] == 0 && LG[55] == 0x50 && LG[56] == 16,
          "ring wraps again: oldest slot 1, the newest last");

    /* refused counter saturates */
    rrec.log.refused = 0xFFFE;
    rlog_refused(0x10, 0);
    rlog_refused(0x10, 0);
    log_get();
    CHECK(le16(LG + 2) == 0xFFFF && LG[4 + 3 * 17] == RLOG_REFUSED && LG[5 + 3 * 17] == 0x10,
          "refused: counted (saturating at 0xFFFF) and logged");

    /* covered by the CRC; survives a reset; cleared with the record */
    rrec_seal(T);
    CHECK(rrec_sealed(), "sealed with the log");
    rrec.log.e[3][1] ^= 1u;
    CHECK(!rrec_sealed(), "the CRC covers the log");
    rrec.log.e[3][1] ^= 1u;
    rrec_pre_reset(PLATFORM_RESET_OTHER, T);
    uint8_t before[58];
    log_get();
    memcpy(before, LG, 58);
    rrec_boot(0x1C000000u, 5u);
    log_get();
    CHECK(!memcmp(before, LG, 58) && rrec.d.resets >= 1, "survives a reset: the log as before it");
    rrec.log.used = 19; /* impossible, with a valid CRC */
    rrec_seal(0);
    rrec_boot(0x1C000000u, 0u);
    log_get();
    CHECK(LG[0] == 0 && le16(LG + 2) == 0 && rrec.d.resets == 0, "log with used > 18 at boot: record cleared");
    rlog_put(0x10, 0x02, 0);
    rrec.log.oldest = 18;
    rrec_seal(0);
    rrec_boot(0x1C000000u, 0u);
    log_get();
    CHECK(LG[0] == 0, "log with oldest >= 18 at boot: record cleared");
    rlog_put(0x10, 0x02, 0);
    rrec.log.e[0][0] ^= 0x80u; /* written after the latest seal, reset without one */
    rrec_boot(0x1C000000u, 0u);
    log_get();
    CHECK(LG[0] == 0, "log changed after the seal, unsealed reset: cleared");
    rlog_put(0x10, 0x02, 0);
    rlog_refused(0x10, 0);
    hyb_diag_radio_clear();
    log_get();
    CHECK(LG[0] == 0 && LG[1] == 0 && le16(LG + 2) == 0 && rrec_sealed(), "sub 0x03 clear: the log too, sealed");
}

static void test_reqlog_link(void)
{
    uint8_t o[16];
    T = 0x2000;
    link_fresh();
    rrec_clear(T);

    /* refused: no hello yet, bad slot */
    CHECK(!link_request_profile(&g_link, 0, false, T), "no hello: refused");
    xfer((const uint8_t[]){0x01, 0, 0}, 3, o);
    CHECK(!link_request_profile(&g_link, 4, false, T), "slot 4: refused");
    log_get();
    CHECK(LG[0] == 2 && LG[4] == RLOG_REFUSED && LG[5] == 0x10 && LG[7] == RLOG_REFUSED && LG[8] == 0x30 &&
              le16(LG + 2) == 2 && LG[6] == 0x20,
          "refused: reason 1 (no hello), reason 3 (bad slot), counted, time / 256");

    /* select: queued (slot 2, kind 1), polled once, completed */
    rrec_clear(T);
    CHECK(link_request_profile(&g_link, 2, false, T), "select 2 accepted");
    poll(o);
    poll(o); /* polled again before the follow-up: logged once */
    xfer((const uint8_t[]){0x06, 0x00, 0x00}, 3, o);
    log_get();
    static const uint8_t sel[] = {RLOG_QUEUED, 0x21, RLOG_POLLED, 1, RLOG_COMPLETED, 1};
    CHECK(LG[0] == 3 && log_seq_at(0, sel, 3), "select: queued 0x21, polled 1 (once), completed 1");

    /* pair: queued (slot 1, kind 2) with pairing on, polled, completed; advertising, then connected to slot 1 */
    rrec_clear(T);
    CHECK(link_request_profile(&g_link, 1, true, T), "pair 1 accepted");
    poll(o);
    xfer((const uint8_t[]){0x03, 0x00, 0x00, 0x00}, 4, o);
    CHECK(o[2] == 0x01 && o[3] == 0x01, "pair follow-up 01 01");
    xfer((const uint8_t[]){0x83, 0x02}, 2, NULL);
    xfer((const uint8_t[]){0x83, 0x13}, 2, NULL);
    log_get();
    static const uint8_t pair[] = {RLOG_QUEUED,  0x12, RLOG_PAIRING, 1,    RLOG_POLLED,  2,    RLOG_COMPLETED, 2,
                                   RLOG_NOTIFY,  0x02, RLOG_NOTIFY,  0x13, RLOG_PAIRING, 0};
    CHECK(LG[0] == 7 && log_seq_at(0, pair, 7),
          "pair: queued 0x12, pairing on, polled 2, completed 2, notification 02 (already on), 13, pairing off");
    xfer((const uint8_t[]){0x83, 0x01}, 2, NULL);
    xfer((const uint8_t[]){0x85, 0x13}, 2, NULL); /* another notification command: not 0x83, not logged */
    log_get();
    CHECK(LG[0] == 8 && LG[4 + 21] == RLOG_NOTIFY && LG[5 + 21] == 0x01, "disconnected 0x01 logged; 0x85's value not");
    CHECK(rrec.d.last_notify == 0x01, "radio record: last notification is the full byte");
    xfer((const uint8_t[]){0x83, 0x33}, 2, NULL);
    CHECK(rrec.d.last_notify == 0x33, "radio record: 0x33 kept whole (connected to slot 3)");

    /* idle replacing a pending select; refused while pending; dropped by the OFF timeout */
    rrec_clear(T);
    CHECK(link_request_profile(&g_link, 0, false, T), "select 0 accepted");
    CHECK(!link_request_profile(&g_link, 3, true, T), "pair while a select is pending: refused");
    CHECK(!link_request_idle(&g_link, false), "idle without replace while a select is pending: refused");
    CHECK(link_request_idle(&g_link, true), "idle with replace");
    link_clear_request(&g_link);
    log_get();
    static const uint8_t repl[] = {RLOG_QUEUED, 0x01, RLOG_REFUSED, 0x21, RLOG_REFUSED, 0x21,
                                   RLOG_REPLACED, 1, RLOG_QUEUED, 0x03, RLOG_DROPPED, 3};
    CHECK(LG[0] == 6 && log_seq_at(0, repl, 6) && le16(LG + 2) == 2,
          "queued 01, refused 21 (pending select) twice, replaced 1, queued idle 03, dropped 3");

    /* a pair pending at a link reset (STOP exit): dropped, pairing off */
    rrec_clear(T);
    link_request_profile(&g_link, 2, true, T);
    link_reset_after_stop(&g_link);
    log_get();
    static const uint8_t rst[] = {RLOG_QUEUED, 0x22, RLOG_PAIRING, 1, RLOG_DROPPED, 2, RLOG_PAIRING, 0};
    CHECK(LG[0] == 4 && log_seq_at(0, rst, 4) && g_link.req == LINK_REQ_NONE, "link reset: pair dropped, pairing off");

    /* stale: pending > 10 s logged once as 0x25, the request kept (no behaviour change) */
    rrec_clear(T);
    link_request_profile(&g_link, 1, false, T);
    link_check_stale(&g_link, T + RLOG_STALE_MS);
    log_get();
    CHECK(LG[0] == 1, "pending exactly 10 s: not stale yet");
    link_check_stale(&g_link, T + RLOG_STALE_MS + 1u);
    link_check_stale(&g_link, T + 3u * RLOG_STALE_MS);
    log_get();
    CHECK(LG[0] == 2 && LG[7] == RLOG_DROPPED && LG[8] == 1 && g_link.req == LINK_REQ_SELECT && !g_link.req_polled,
          "pending > 10 s: 0x25 once, the select still pending");
    poll(o);
    xfer((const uint8_t[]){0x06, 0x00, 0x00}, 3, o);
    CHECK(o[2] == 0x01, "the stale select still completes when the radio asks");
    link_fresh();
}

static void test_reqlog_task(void)
{
    /* On battery: hello, automatic select of profile 0, connected */
    boot(true);
    R.alive = R.connect_on_select = R.disconnect_on_idle = true;
    passes(30);
    CHECK(g_link.active_slot == 0, "battery: connected to profile 0");
    log_get();
    static const uint8_t autosel[] = {RLOG_QUEUED, 0x01, RLOG_POLLED, 1, RLOG_COMPLETED, 1, RLOG_NOTIFY, 0x03};
    CHECK(log_seq_at(log_find(RLOG_QUEUED, 0x01, 0), autosel, 4), "automatic select: queued 01, polled, completed, 03");

    /* Key presses through the key-task hook: 0x10 for profile keys, 0x11 for the others */
    hyb_diag_radio_clear();
    output_key_pressed(0x7E05);
    output_key_pressed(0x7E0D);
    output_key_pressed(0x7E0F);
    output_key_pressed(0x7E0A);
    output_key_pressed(0x7E10);
    output_key_pressed(0x7E11);
    log_get();
    static const uint8_t keys[] = {0x10, 0x05, 0x10, 0x0D, 0x10, 0x0F, 0x11, 0x0A, 0x11, 0x10, 0x11, 0x11};
    CHECK(LG[0] == 6 && log_seq_at(0, keys, 6), "key presses: 10/05 10/0D 10/0F 11/0A 11/10 11/11");

    /* Fn+Q while connected to 0: pair 0; the radio advertises (pairing on before the poll) */
    hyb_diag_radio_clear();
    output_key_pressed(0x7E0D);
    output_bluetooth_key(0x7E0D);
    passes(10);
    log_get();
    static const uint8_t fnq[] = {0x10, 0x0D, RLOG_QUEUED, 0x02, RLOG_PAIRING, 1, RLOG_POLLED, 2, RLOG_COMPLETED, 2,
                                  RLOG_NOTIFY, 0x02};
    CHECK(log_seq_at(0, fnq, 6), "Fn+Q: key, queued pair 0, pairing on, polled, completed, advertising");

    /* USB plugged with the output choice Bluetooth (hybrid.md 4, revised): only the power entry; no output change,
     * no idle request (before the revision this was the second battery test's suspect: an idle left pending). */
    output_key_pressed(0x7E02);
    output_bluetooth_key(0x7E02);
    passes(10);
    hyb_diag_radio_clear();
    pin_bat = false;
    pass();
    log_get();
    static const uint8_t plug[] = {RLOG_POWER, 0};
    CHECK(LG[0] == 1 && log_seq_at(0, plug, 1) && g_link.req == LINK_REQ_NONE && output_is_bluetooth(),
          "USB plugged: power 0 only, output stays Bluetooth, no idle");

    /* A radio that stopped polling: the toggle to USB leaves its idle request pending; then Fn+Ctrl+1 (select
     * profile 0) is refused with reason 2, the pending kind idle (3). */
    R.alive = false;
    hyb_diag_radio_clear();
    output_key_pressed(0x7E10);
    output_bluetooth_key(0x7E10);
    log_get();
    static const uint8_t tusb[] = {0x11, 0x10, RLOG_QUEUED, 0x03, RLOG_OUTPUT, 0};
    CHECK(log_seq_at(0, tusb, 3) && g_link.req == LINK_REQ_IDLE && !output_is_bluetooth(),
          "toggle to USB: key, idle queued (pending), output 0");
    output_key_pressed(0x7E02);
    output_bluetooth_key(0x7E02);
    log_get();
    static const uint8_t refused[] = {0x10, 0x02, RLOG_REFUSED, 0x23};
    CHECK(log_seq_at(3, refused, 2) && le16(LG + 2) == 1 && g_link.req == LINK_REQ_IDLE,
          "select pressed while the idle is pending: refused, reason 2 with kind 3 (0x23), counted");
    passes(RLOG_STALE_MS - 50u);
    log_get();
    CHECK(log_count(RLOG_DROPPED, 3) == 0, "idle pending < 10 s: not logged as stale");
    passes(100);
    passes(RLOG_STALE_MS);
    log_get();
    CHECK(log_count(RLOG_DROPPED, 3) == 1 && g_link.req == LINK_REQ_IDLE && LG[0] == 6,
          "idle pending > 10 s: 0x25 03 logged once, still pending");

    /* Toggle to Bluetooth on USB power (radio back): output change logged before the select it requests */
    R.alive = true;
    attn_pending = 1;
    passes(20);
    CHECK(g_link.req == LINK_REQ_NONE, "radio back: the idle completes");
    hyb_diag_radio_clear();
    output_key_pressed(0x7E10);
    output_bluetooth_key(0x7E10);
    passes(10);
    log_get();
    static const uint8_t tog[] = {0x11, 0x10, RLOG_OUTPUT, 1, RLOG_QUEUED, 0x01, RLOG_POLLED, 1, RLOG_COMPLETED, 1};
    CHECK(log_seq_at(0, tog, 5), "toggle: key, output 1, select queued, polled, completed");

    /* Unplugged: power 1 (output stays Bluetooth: no output entry) */
    hyb_diag_radio_clear();
    pin_bat = true;
    pass();
    log_get();
    CHECK(LG[0] >= 1 && LG[4] == RLOG_POWER && LG[5] == 1 && log_count(RLOG_OUTPUT, -1) == 0,
          "unplugged with the output choice Bluetooth: power 1, no output change");

    /* Survives the firmware's reset (USB power while OFF from battery) with the scan task's boot */
    passes(30);
    output_bluetooth_key(0x7E0B);
    pass();
    pass();
    log_get();
    uint8_t before[58];
    memcpy(before, LG, 58);
    CHECK(log_find(RLOG_QUEUED, 0x03, 0) >= 0, "power-off: idle queued");
    pin_bat = false;
    reset_armed = 1;
    resets = 0;
    if (!setjmp(reset_jmp)) {
        pass();
    }
    reset_armed = 0;
    fake_csr = 0x1C000000u;
    boot(false);
    fake_csr = 0x0C000000u;
    log_get();
    CHECK(resets == 1 && LG[0] >= before[0] && !memcmp(LG + 4, before + 4, 3u * before[0]),
          "the log survives the reset the firmware makes");
    R.alive = false;
}

/* Attention pulse (hybrid.md 5.6): a CPU running the wait loop, `cost` cycles per counter read, at `hz`. */
static uint64_t sim_cyc;
static uint32_t sim_psc, sim_reload, sim_cost;
static uint32_t sim_tim2(void)
{
    sim_cyc += sim_cost;
    return (uint32_t)((sim_cyc / (sim_psc + 1u)) & 0xFFFFu);
}
static uint32_t sim_systick(void)
{
    sim_cyc += sim_cost;
    return sim_reload - (uint32_t)(sim_cyc % (sim_reload + 1u));
}

static void test_pulse(void)
{
    CHECK(HYB_ATTN_PULSE_US == 1600u, "default attention pulse 1600 us");
    static const uint32_t clocks[2] = {4000000u, 32000000u};
    static const uint32_t lens[2] = {500u, 1600u};
    for (unsigned c = 0; c < 2; c++) {
        uint32_t hz = clocks[c], per_us = hz / 1000000u;
        for (unsigned l = 0; l < 2; l++) {
            uint32_t us = lens[l];
            /* TIM2: prescaler for 4 ticks/µs (ec-scan.md, PSC = hz / 4 MHz - 1), start just before a wrap */
            sim_psc = hz / 4000000u - 1u;
            sim_cost = 9u;
            sim_cyc = (uint64_t)(0xFFF0u) * (sim_psc + 1u) + 3u;
            uint64_t c0 = sim_cyc;
            hyb_wait_up16(sim_tim2, hyb_attn_tim2_ticks(us));
            double got = (double)(sim_cyc - c0) / per_us;
            double slack = 2.0 * sim_cost / per_us + 0.5; /* the last poll and the first read's partial tick */
            CHECK(got >= us && got <= us + slack, "TIM2 pulse at %u MHz for %u us: %.2f us", (unsigned)(hz / 1000000u),
                  (unsigned)us, got);
            /* SysTick fallback: down-counter at the core clock, 1 ms reload */
            sim_reload = hz / 1000u - 1u;
            sim_cyc = 12345u;
            c0 = sim_cyc;
            hyb_wait_down(sim_systick, sim_reload, hyb_attn_systick_cycles(hz, us));
            got = (double)(sim_cyc - c0) / per_us;
            CHECK(got >= us && got <= us + slack, "SysTick pulse at %u MHz for %u us: %.2f us",
                  (unsigned)(hz / 1000000u), (unsigned)us, got);
        }
    }
}

/* hybrid.md 4 (revised 2026-12-01): the output is one stored choice, changed only by the user's keys; vectors 20/20b. */
static bool radio_got_key(void)
{
    for (int i = 0; i < R.nlog; i++) {
        if (R.log[i][0] == 0x01 && R.log[i][2] == 0x04) {
            return true;
        }
    }
    return false;
}

static void test_output_choice(void)
{
    kb_report_t kr;
    memset(&kr, 0, sizeof kr);
    kr.slots[0] = 0x04;
#if !defined(IKAROSU_VARIANT_RECOVERY)
    settings_t chk;
#endif

    /* The task's settings writer is static: let a save left over from the previous test finish first (a real reset
     * would clear it). */
    boot(false);
    passes(3000);

    /* Battery with the choice USB (the default): nothing typed, no automatic selection, no fallback. */
    boot_out(true, false);
    R.alive = R.connect_on_select = R.disconnect_on_idle = true;
    passes(50);
    CHECK(clock_battery && !output_is_bluetooth() && output_on_battery(), "battery, choice USB: output USB, 4 MHz");
    CHECK(g_link.hello && R.selects == 0 && R.pairs == 0 && g_link.req == LINK_REQ_NONE,
          "battery, choice USB: hello, no automatic select");
    report_keyboard(&kr);
    passes(3000);
    CHECK(!radio_got_key() && R.selects == 0 && !output_is_bluetooth(), "battery, choice USB: no key to the radio, no fallback");
    bool on;
    (void)output_led_override(0, T, &on); /* indicators keep working (no crash, no change of output) */
    CHECK(!output_is_bluetooth(), "indicators do not change the output");

    /* A profile key on battery sets Bluetooth (7 step 2) and is saved like the profile (main). */
    int w0 = ee_writes;
    output_bluetooth_key(0x7E03);
    CHECK(output_is_bluetooth() && g_link.req == LINK_REQ_SELECT && g_link.req_slot == 1, "Fn+Ctrl+2 on battery: Bluetooth, select 1");
    passes(30);
    CHECK(g_link.active_slot == 1 && R.connected == 1, "connected to 1");
    R.nlog = 0;
    report_keyboard(&kr);
    passes(10);
    CHECK(radio_got_key(), "keys go to the radio now");
    passes(800);
#if !defined(IKAROSU_VARIANT_RECOVERY)
    CHECK(ee_writes > w0 && (ee[321] & 0x20) && settings_parse(&chk, ee) && chk.output_bt && chk.last_profile == 1,
          "main: choice Bluetooth saved in byte 321 bit 5 with profile 1");
#else
    CHECK(ee_writes == w0, "recovery: the record is never written");
#endif

    /* Power changes never change the output, and cost no EEPROM writes (vector 20). */
    w0 = ee_writes;
    int idles = R.idles, sels = R.selects;
    for (int i = 0; i < 3; i++) {
        pin_bat = false;
        passes(40);
        CHECK(output_is_bluetooth() && !clock_battery && R.connected == 1 && R.idles == idles,
              "v20 plug %d: output Bluetooth, connection up, no idle", i);
        pin_bat = true;
        passes(40);
        CHECK(output_is_bluetooth() && clock_battery, "unplug %d: output Bluetooth", i);
    }
    passes(800);
    CHECK(ee_writes == w0, "power changes: no settings write");
    CHECK(R.selects == sels + 3 && R.last_select == 1, "each unplug with Bluetooth: automatic select of the last-used profile");

    /* Fn+Ctrl+0 (0x7E11) on battery sets USB; idle requested; saved (main). */
    output_toggle();
    CHECK(!output_is_bluetooth(), "Fn+Ctrl+0 on battery: USB");
    passes(30);
    CHECK(R.idles == idles + 1 && R.connected == -1, "Fn+Ctrl+0: idle requested, Bluetooth host released");
    passes(800);
#if !defined(IKAROSU_VARIANT_RECOVERY)
    CHECK(!(ee[321] & 0x20) && settings_parse(&chk, ee) && !chk.output_bt, "main: choice USB saved");
#endif
    R.nlog = 0;
    report_keyboard(&kr);
    passes(2000);
    CHECK(!radio_got_key() && !output_is_bluetooth(), "battery, choice USB again: nothing to the radio");

    /* Power-off and STOP wake on battery leave the choice alone (no select after wake). */
    sels = R.selects;
    output_bluetooth_key(0x7E0B);
    pass();
    pass();
    CHECK(stop_calls >= 1 && !output_hybrid_powered(), "power-off on battery: STOP");
    stop_result = true;
    pass();
    stop_result = false;
    passes(50);
    CHECK(output_hybrid_powered() && !output_is_bluetooth() && R.selects == sels, "STOP wake: output USB, no select");

    /* The toggle from USB on battery: Bluetooth, select of the last-used profile (4 step 3). */
    output_bluetooth_key(0x7E10);
    CHECK(output_is_bluetooth() && g_link.req == LINK_REQ_SELECT && g_link.req_slot == 1, "toggle on battery: Bluetooth, select 1");
    passes(30);
    CHECK(g_link.active_slot == 1, "toggle on battery: connected to 1");

    /* Reset keeps the choice (boot reads the record): battery boot with Bluetooth stored selects automatically. */
    boot_out(true, true);
    R.alive = R.connect_on_select = true;
    passes(50);
    CHECK(output_is_bluetooth() && R.selects == 1, "reset with choice Bluetooth: output Bluetooth, automatic select");

    /* Vector 20b: USB unplugged with the choice USB: output stays USB, no select; profile keys still work. */
    boot_out(false, false);
    R.alive = R.connect_on_select = R.disconnect_on_idle = true;
    passes(50);
    CHECK(!output_is_bluetooth() && R.selects == 0, "USB power, choice USB");
    pin_bat = true;
    passes(100);
    CHECK(!output_is_bluetooth() && clock_battery && R.selects == 0 && g_link.req == LINK_REQ_NONE,
          "v20b unplugged: output USB, no automatic select");
    R.nlog = 0;
    report_keyboard(&kr);
    passes(10);
    CHECK(!radio_got_key(), "v20b nothing typed over the radio");
    output_bluetooth_key(0x7E06); /* pair profile 0 */
    CHECK(output_is_bluetooth() && g_link.pairing, "v20b pair key on battery: Bluetooth, pairing");
    passes(30);
    CHECK(R.pairs == 1 && R.last_pair == 0, "v20b pair 0 sent");

    /* Plugged in again while pairing/advertising on Bluetooth: output stays Bluetooth, no idle. */
    idles = R.idles;
    pin_bat = false;
    passes(40);
    CHECK(output_is_bluetooth() && R.idles == idles, "plug while on Bluetooth: output and radio untouched");
}

int main(void)
{
    test_link();
    test_logic();
#if !defined(IKAROSU_VARIANT_RECOVERY)
    test_writer();
#endif
    test_task();
    test_output_choice();
    test_record();
    test_record_link();
    test_record_task();
    test_reqlog_layout();
    test_reqlog_link();
    test_reqlog_task();
    test_pulse();
    (void)dump;
#if defined(IKAROSU_VARIANT_RECOVERY)
    printf("host hybrid tests (recovery): %d checks, %d failures\n", checks, failures);
#else
    printf("host hybrid tests (main): %d checks, %d failures\n", checks, failures);
#endif
    return failures ? 1 : 0;
}
