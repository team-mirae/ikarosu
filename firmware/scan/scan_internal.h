/*
 * EC scan module internals shared by its RAM-resident pass (scan_ram.c), the flash-resident ADC and timer
 * code (scan_hw.c), the pure logic (scan_logic.c), the task (scan_task.c) and the host tests.
 * archived-docs/20261202/spec/ec-scan.md, calibration.md.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef SCAN_INTERNAL_H
#define SCAN_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>

#include "platform.h"
#include "stm32l072_regs.h"

/* ---- Pins (ec-scan.md "Hardware interface") ------------------------------------------------------ */

#define SCAN_ROW_PINS_MASK  0x0C07u        /* PB0, PB1, PB2, PB10, PB11: rows 0-4, active low */
#define SCAN_MUX_ADDR_POS   12u            /* PB12-PB14: multiplexer address bits 0-2 */
#define SCAN_MUX_ADDR_MASK  (7u << 12)
#define SCAN_PB_SELB        (1u << 15)     /* PB15: select B, high for columns 8-14 */
#define SCAN_PB_ALL_OFF     0xFC07u        /* every row and multiplexer pin (power-off) */
#define SCAN_PC_SELA        (1u << 6)      /* PC6: select A, high for columns 0-7 */
#define SCAN_PC_OPAMP       (1u << 7)      /* PC7: op-amp enable */
#define SCAN_PC_DISCHARGE   (1u << 8)      /* PC8: sense-capacitor discharge */
#define SCAN_PC_SENSOR_PWR  (1u << 14)     /* PC14: sensor board power */
#define SCAN_PC_POWER_SRC   13u            /* PC13 input: high = on battery */
#define SCAN_PD_PD2         (1u << 2)      /* PD2: driven low at the start of every pass */
#define SCAN_PA_ADC_PIN     1u             /* PA1 = ADC_IN1 */
#define SCAN_ADC_CHANNEL    1u

/* ---- Timing (4 MHz TIM2 counter, 4 ticks per µs) -------------------------------------------------- */

#define SCAN_TICKS_PER_US          4u
#define SCAN_TIMER_HZ              4000000u
#define SCAN_USB_DISCHARGE_TICKS   (2u * SCAN_TICKS_PER_US)   /* >= 2 µs from PC8 assertion */
#define SCAN_USB_SETTLE_TICKS      (2u * SCAN_TICKS_PER_US)   /* >= 2 µs row settle */
#define SCAN_BAT_DISCHARGE_TICKS   (4u * SCAN_TICKS_PER_US)   /* >= 4 µs from the last release */
#define SCAN_BAT_SETTLE_TICKS      (25u * SCAN_TICKS_PER_US)  /* >= 25 µs row settle */
/* Op-amp warm-up (ec-scan.md "Start of pass" step 6, revised 2026-12-01 after the hardware failure): minimum time
 * from the PC7-high write (t_on) to column 0's multiplexer address write, on every pass. One constant per power
 * source, in µs, so the hardware sweep of open question 8 can rebuild with another value
 * (IKAROSU_SCAN_WARMUP_USB_US / _BAT_US in firmware/build.sh). Spec values: >= 100 µs USB, >= 200 µs battery. */
#ifndef SCAN_OPAMP_WARMUP_USB_US
#define SCAN_OPAMP_WARMUP_USB_US   100u
#endif
#ifndef SCAN_OPAMP_WARMUP_BAT_US
#define SCAN_OPAMP_WARMUP_BAT_US   200u
#endif
#define SCAN_USB_WARMUP_TICKS      (SCAN_OPAMP_WARMUP_USB_US * SCAN_TICKS_PER_US)
#define SCAN_BAT_WARMUP_TICKS      (SCAN_OPAMP_WARMUP_BAT_US * SCAN_TICKS_PER_US)
_Static_assert(SCAN_USB_WARMUP_TICKS <= 40000u && SCAN_BAT_WARMUP_TICKS <= 40000u, "warm-up must fit the 16-bit timer");
#define SCAN_CELL_POLLS            5000u                      /* ADSTP / EOC polls per cell */
#define SCAN_ADC_WAIT_TICKS        (1000u * SCAN_TICKS_PER_US) /* every other ADC wait: 1 ms */
#define SCAN_ADC_INIT_POLLS        100000u                    /* ADCAL / ADRDY at init */
#define SCAN_ADC_VREG_US           2000u                      /* regulator start-up wait, >= 2 ms */
#define SCAN_ADC_STRIKES           3u                         /* passes in a row ending in a timeout */
#define SCAN_RATE_INDEX_DEFAULT    4u
#define SCAN_RATE_INDEX_BATTERY    6u
#define SCAN_RATE_COUNT            7u

/* ADC_CFGR2 values */
#define SCAN_CFGR2_CKMODE_USB      (1u << ADC_CFGR2_CKMODE_Pos)  /* PCLK/2 */
#define SCAN_CFGR2_CKMODE_BAT      (2u << ADC_CFGR2_CKMODE_Pos)  /* PCLK/4 */
#define SCAN_CFGR2_OVS_BITS        (ADC_CFGR2_OVSE | ADC_CFGR2_OVSR | ADC_CFGR2_OVSS)
#define SCAN_CFGR2_OVS_4X          (ADC_CFGR2_OVSE | (1u << ADC_CFGR2_OVSR_Pos) | (2u << ADC_CFGR2_OVSS_Pos))

/* ---- Geometry ------------------------------------------------------------------------------------- */

#define SCAN_COLS   15u
#define SCAN_ROWS   5u
#define SCAN_CELLS  75u          /* RAM state index: col * 5 + row (as the settings record) */
#define SCAN_CELL(col, row) ((unsigned)(col) * SCAN_ROWS + (row))

/* ---- Factory calibration (calibration.md "Factory data") ----------------------------------------- */

#define SCAN_FACTORY_F1_ADDR     0x08081100u
#define SCAN_FACTORY_VALID_ADDR  0x08081310u
#define SCAN_FACTORY_VALID       0xAAAAu
#define SCAN_FACTORY_INDEX(col, row) ((unsigned)(col) * 8u + (row))
#define SCAN_REST_SAMPLES        16u
#define SCAN_REST_MAX            700u
#define SCAN_F1_MIN              800
#define SCAN_F1_MAX              2600
#define SCAN_HYSTERESIS          50u

/* ---- Tables (RAM-resident data: the pass reads them every cell) ----------------------------------- */

extern uint16_t scan_row_mask[SCAN_ROWS];      /* 0x0001, 0x0002, 0x0004, 0x0400, 0x0800 */
extern uint8_t scan_populated[SCAN_COLS];      /* bit r = row r populated */
extern const uint16_t scan_period_us[SCAN_RATE_COUNT];

/* ---- Per-key decision state (calibration.md) ------------------------------------------------------ */

#define SCAN_KEY_DOWN    0x20u

/* No rapid trigger (calibration.md "No rapid trigger", 2026-12-01): no latched flag, no extreme. */
#define SCAN_KEY_TSET    0x40u /* scan_key_val holds the factory threshold T */
#define SCAN_KEY_NMASK   0x1Fu /* valid readings counted, up to 16 */
/* Edge confirmation (2026-12-02, as stock A2.49 under emulation: neither edge on a single reading). Up: one
 * reading over the press line sets PEND, a second in a row reports the press. Down: the first reading under the
 * release line sets PEND and stamps scan_key_rel; the release is reported only once every reading has stayed under
 * the line for SCAN_RELEASE_MS. Any reading back on the held side clears PEND. */
#define SCAN_KEY_PEND    0x80u
#define SCAN_RELEASE_MS  20u
/* Per key, packed (2026-12-02; was a 6-byte struct): the sum of the first 16 valid readings, replaced by the
 * factory threshold T once it is set; and the state byte: count, SCAN_KEY_DOWN, SCAN_KEY_TSET. */
extern uint16_t scan_key_val[SCAN_CELLS];
extern uint8_t scan_key_st[SCAN_CELLS];
extern uint8_t scan_key_rel[SCAN_CELLS];       /* low byte of scan_pass_ms at the first reading under the release line */
extern uint32_t scan_scale[SCAN_CELLS];        /* Q16 permille per count, from the fallback range */

/* Decision parameters for one pass (calibration.md "Per pass"), built by scan_params_snapshot. The fallback is
 * always classic: the settings record's rapid-trigger byte is never read here. */
typedef struct {
    uint16_t press_point;    /* classic P = A, capped at 1000 */
    uint16_t release_point;  /* classic R = max(Z, A - H), or Z if A <= H */
} scan_params_t;

extern scan_params_t scan_params;

/* ---- Diagnostic record (calibration.md "State and lifetime", ec-scan.md "Scan timing record"; usb.md 7.5) ---- */

#define SCAN_DIP_SW5_PIN 7u     /* PA7, active low: ON = the 0xF0 diagnostic is answered and readings collected */

/* Per key position (RAM index col * 5 + row): latest valid reading, minimum, maximum, logical-state changes
 * (kinds 0-2, 7), and the chatter counters (kinds 8-11, usb.md 7.5): short presses, quick re-presses, highest
 * reading while up, lowest reading while down. Written only by scan_decide (RAM code), and only while SW5 read ON
 * at the start of the pass. */
extern uint16_t scan_diag_latest[SCAN_CELLS];
extern uint16_t scan_diag_min[SCAN_CELLS];
extern uint16_t scan_diag_max[SCAN_CELLS];
extern uint16_t scan_diag_changes[SCAN_CELLS];
extern uint16_t scan_diag_short[SCAN_CELLS];    /* kind 8: released < 20 ms after the press began */
extern uint16_t scan_diag_quick[SCAN_CELLS];    /* kind 9: pressed < 30 ms after the key's previous release */
extern uint16_t scan_diag_up_max[SCAN_CELLS];   /* kind 10: highest reading decided "up", 0 before any */
extern uint16_t scan_diag_down_min[SCAN_CELLS]; /* kind 11: lowest reading decided "down", 0xFFFF before any */
extern uint8_t scan_diag_collect; /* this pass: SW5 ON */

#define SCAN_DIAG_SHORT_MS 20u /* kind 8 */
#define SCAN_DIAG_QUICK_MS 30u /* kind 9 */

/* Time of the latest logical-state change of each key (its press or its release), in RTOS ticks (1 ms), from
 * scan_pass_ms, low 16 bits (2026-12-02; was 32-bit). Kept whatever SW5 says (it is never reported), so a press
 * that began with SW5 OFF is still timed right. Every comparison is "< 30 ms", so only short ages must be exact:
 * scan_diag_age_edges keeps every age at most SCAN_EDGE_OLD_MS + 16 s, below the 16-bit wrap, by pulling older
 * edges forward to SCAN_EDGE_OLD_MS ago (at boot and after a long gap: every edge). */
extern uint16_t scan_diag_edge_ms[SCAN_CELLS];
#define SCAN_EDGE_OLD_MS 32768u

/* Flash, scan task, before each pass: the 16-bit edge ages (see scan_diag_edge_ms). */
void scan_diag_age_edges(uint32_t now_ms);

/* Milliseconds (RTOS ticks) at the start of the current pass: set by flash code (scan_task.c) before each pass,
 * read by the decision. */
extern uint32_t scan_pass_ms;

/* Scan timing record, 4 MHz ticks. Written only by the RAM pass code (and scan_diag_note_adc_timeout). */
typedef struct {
    uint16_t warm_last, warm_min, warm_max; /* t_on -> first cell's ADSTART */
    uint16_t pass_last, pass_max;           /* t_on -> end-of-pass PC7 write */
    uint16_t off_last;                      /* previous end-of-pass PC7 write -> t_on; 0xFFFF unknown/too long */
    uint16_t adc_timeouts, invalid;         /* since boot or reset, saturating */
    uint32_t passes;                        /* completed passes since boot, wrapping */
    uint16_t prev_off;                      /* timer at the previous end-of-pass PC7 write */
    uint8_t prev_off_valid;                 /* 0 after boot or a pause: the next off time reads 0xFFFF */
} scan_timing_t;
extern scan_timing_t scan_timing;

/* Diagnostic reset requests (usb.md 7.5 sub 0x03): the USB task increments scan_diag_reset_req; the next pass
 * applies it (scan_pass_cells) and copies it to its own count, so no request is lost. */
extern volatile uint8_t scan_diag_reset_req;

/* Boot: minimum 0xFFFF, the rest 0; off time unknown. */
void scan_diag_init(void);
/* Flash, scan task: a pending diagnostic reset (sub 0x03), before the cells of a pass. */
void scan_diag_reset_apply(void);

/* Flash code: scanning paused (timer stopped, sensor off, power saving, > 16 ms since the last pass), so the next
 * off time can't be measured with the 16-bit timer. */
static inline void scan_diag_gap(void) { scan_timing.prev_off_valid = 0u; }

/* ---- RAM code (scan_ram.c, section .RamFunc) ------------------------------------------------------ */

#ifdef PLATFORM_HOST_MODEL
#define SCAN_RAMFUNC __attribute__((noinline))
#define SCAN_RAMDATA
void host_model_step(void);
#define SCAN_HW_SYNC() host_model_step()
#else
#define SCAN_RAMFUNC __attribute__((section(".RamFunc"), noinline, used))
#define SCAN_RAMDATA __attribute__((section(".data")))
#define SCAN_HW_SYNC() do { } while (0)
#endif

/* One pass (ec-scan.md "Start of pass" 4 and 6, "Per column", "Per populated cell", "End of pass" 1-2) into
 * `matrix` (5 rows x 15-bit columns): a pending diagnostic reset, SW5 read, rows high + op-amp on (t_on), the
 * timed op-amp warm-up with interrupts on, the 69 cells with the pipelined decision, the op-amp off, and the
 * scan timing record. Steps 1-2 and 5 (sensor power, ADC, settings snapshot) and the battery ADC disable are the
 * caller's (scan_hw.c). Returns SCAN_CELLS_CHANGED if any bit of `matrix` changed, plus SCAN_CELLS_ADC_DEAD if
 * the ADC stopped answering: once SCAN_DEAD_CELLS cells in a row timed out, the rest of the pass is not converted
 * (no more polls with interrupts masked) and every sample of the pass counts as invalid. The caller then treats
 * the pass as an ADC timeout (recovery, strike). Flash code calls it: long call. */
#define SCAN_CELLS_CHANGED  1u
#define SCAN_CELLS_ADC_DEAD 2u
#define SCAN_DEAD_CELLS     2u
PLATFORM_LONG_CALL unsigned scan_pass_cells(uint16_t *matrix, bool battery);

/* A pass ended by an ADC timeout (ec-scan.md "Scan timing record"): count it (saturating). RAM code. */
PLATFORM_LONG_CALL void scan_diag_note_adc_timeout(void);

/* Decide one sample (calibration.md "Decision order"); `valid` false = invalid sample (keeps the logical
 * state). Returns the key's resulting logical state. Called from scan_pass_cells and the host tests. */
PLATFORM_LONG_CALL bool scan_decide(unsigned col, unsigned row, uint16_t reading, bool valid);

/* ---- Pure logic (scan_logic.c) ------------------------------------------------------------------- */

/* Travel in permille of the key's fallback range, capped at 1100 (calibration.md "Fallback: per-key range"). */
uint32_t scan_scale_for(uint16_t baseline, uint16_t peak);
uint16_t scan_travel(uint16_t reading, uint16_t baseline, uint32_t scale);

/* Per-key ranges and decision state at load (calibration.md): scales from g_settings, every key up. */
void scan_calib_init(void);

/* The pass's settings snapshot (calibration.md "Per pass"). */
void scan_params_snapshot(scan_params_t *p);

/* Effective scan-rate index (6 on battery, else the stored rate, 4 if out of range) and its divider. */
unsigned scan_effective_rate(bool battery, unsigned stored_rate);
unsigned scan_rate_divider(unsigned index);
uint16_t scan_period_ticks(unsigned index);

/* TIM2 compare re-basing (ec-scan.md "Timer interrupt" step 2). */
uint16_t scan_next_compare(uint16_t compare, uint16_t counter, uint16_t period);

/* TIM2 prescaler for 4 ticks/µs at a core clock (PSC = hz / 4 MHz - 1). */
uint32_t scan_timer_psc(uint32_t core_hz);

/* Oversampling wanted (ec-scan.md "ADC states"): requested and the effective rate isn't 1 kHz. */
bool scan_oversampling_wanted(bool battery, unsigned effective_index, bool usb_request, bool bat_request);

/* Publishing (ec-scan.md "Publishing"): rows 0-4 in order, one message per changed row, the first flagged.
 * `send` returns false when the queue is full: publishing stops there. Returns the number of rows sent. */
typedef bool (*scan_send_fn)(unsigned row, uint16_t cols, bool first, void *ctx);
unsigned scan_publish_rows(const uint16_t live[SCAN_ROWS], uint16_t published[SCAN_ROWS], scan_send_fn send,
                           void *ctx);

/* ADC timeout rule: a pass that ended in a timeout adds a strike, a completed pass clears them. True when
 * the count reaches SCAN_ADC_STRIKES (the caller resets the MCU). */
bool scan_adc_strike(uint8_t *count, bool timed_out);

/* ---- Hardware sequences (scan_hw.c, flash) ------------------------------------------------------ */

typedef enum {
    SCAN_PASS_SAME = 0,      /* pass done, no bit changed */
    SCAN_PASS_CHANGED = 1,   /* pass done, some bit changed */
    SCAN_PASS_ADC_TIMEOUT = 2, /* an ADC wait timed out: the pass ended early; the ADC needs recovery */
} scan_pass_result_t;

/* Board pins and ADC (ec-scan.md "Initialisation" 1-5). */
void scan_gpio_init(void);
void scan_adc_init(bool battery);
/* ADC recovery after a timeout (ec-scan.md "ADC states"): ADDIS, clock off, reset pulse, init again. */
void scan_adc_recover(void);

/* One complete pass into `matrix`: start of pass, cells, end of pass. */
scan_pass_result_t scan_pass(uint16_t *matrix);

/* State of the ADC/power side, owned by the scan task. */
extern bool scan_on_battery;      /* the power mode last applied by scan_power_finish_switch */
extern bool scan_os_applied;      /* oversampling currently in ADC_CFGR2 */
extern uint8_t scan_rate_applied; /* effective index the timer runs at (0xFF = none yet) */
extern bool scan_timer_running;   /* TIM2 counter configured (the 1 ms ADC waits use it) */
extern bool scan_adc_needs_recovery; /* an ADC wait timed out: recover before the next pass */

#endif /* SCAN_INTERNAL_H */
