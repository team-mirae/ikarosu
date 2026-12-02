/*
 * EC scan module: public interface for the other modules (hybrid, USB, keys).
 * archived-docs/20261202/spec/ec-scan.md, calibration.md, tasks.md "Scan task loop"; hybrid.md for the power hooks.
 *
 * The module provides scan_task (core/app.h), platform_matrix_hw_init (platform.h), TIM2_IRQHandler, and
 * loads the settings record (settings_record.h) at boot.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef SCAN_H
#define SCAN_H

#include <stdbool.h>
#include <stdint.h>

/* ---- Hooks the scan task calls (weak defaults in scan_task.c; other modules define the strong ones) ---- */

/* Once, when the scan task starts, before the scan timer is set up (tasks.md "Which task runs first"): the
 * hybrid module sets up the radio SPI link here (ending PD2's high phase). Default: nothing. */
void scan_hook_task_start(void);

/* Every loop, before power saving and the wait for the scan tick (tasks.md "Scan task loop" 2-3): hybrid
 * service (button, critical battery, off/sleep states) and the power-source clock switch. Return false to
 * skip this loop's pass (off, sleep, a state that blocked on its own); the hook must block (notification
 * with timeout, vTaskDelay) when it keeps returning false. Default: true (always scan, USB power). */
bool scan_hook_power_service(void);

/* USB power saving inputs (ec-scan.md "USB power saving"), used by the recovery variant only:
 * USB module: true when the host is absent (not mounted, or suspended without remote wakeup armed).
 * Hybrid module: true when the output is Bluetooth. Defaults: false. */
bool scan_hook_usb_idle(void);
bool scan_hook_output_bluetooth(void);

/* ---- Calls for other modules ------------------------------------------------------------------------ */

/* One extra pass right away (USB resume, usb.md): notifies the scan task. Task context only. */
void scan_request_pass(void);

/* Hybrid: power-source switch, between passes, inside the hybrid's critical section (hybrid.md 3):
 *   scan_power_prepare_switch();       ADC disabled (bounded 1 ms waits)
 *   ...switch SYSCLK, update platform_core_clock_hz, SysTick...
 *   scan_power_finish_switch(battery); TIM2 prescaler (count kept), ADC CKMODE/AUTOFF, on USB ADEN + ADRDY
 * Both return false on an ADC timeout; the scan task then recovers the ADC before the next pass. The scan's
 * battery mode (settle, discharge reference, 11 ms period, oversampling source) follows the last finish
 * call, not the pin: without the hybrid module the scan stays in USB mode. */
bool scan_power_prepare_switch(void);
bool scan_power_finish_switch(bool battery);

/* PC13 read live: true = on battery. */
bool scan_battery_pin(void);

/* Hybrid: scan timer interrupt off (power-off, sleep) / re-armed with compare = counter + period
 * (power-on, wake). The 4 MHz counter keeps running in both cases. */
void scan_timer_stop(void);
void scan_timer_rearm(void);

/* Hybrid: sensor power. Off: ADC disabled; all_pins = power-off (PC14, PC7, PC8, PC6 and every PB row and
 * multiplexer pin low), else sleep (PC14 and PC7 low). On: PC14 high, ADC enabled unless auto-off (no
 * ADRDY wait); the caller waits 10 ms before scanning. */
void scan_sensor_off(bool all_pins);
void scan_sensor_on(void);

/* Hybrid: power-off / sleep publishing (ec-scan.md "Publishing"): reset the matrix queue, queue five
 * all-released rows (blocking until accepted, the first flagged as start of batch), clear the live matrix
 * and the published copy. Key decision state is kept. Scan task only. */
void scan_publish_released(void);

/* Hybrid: one wake-probe pass into `scratch` (5 rows, cleared here). True if any key is down. A normal pass
 * otherwise: it feeds rest learning and the keys' decision state. On an ADC timeout returns false (the ADC
 * is recovered and the timeout counts as a strike). Sensor power and the 10 ms settle are the caller's. */
bool scan_probe_pass(uint16_t scratch[5]);

/* Diagnostic command 0xF0 (usb.md 7.5): scan/scan_diag.c provides the read-only views declared in
 * usb/pfu_diag.h (scan_diag_value, scan_diag_request_reset, scan_diag_timing). */

/* The live matrix (5 rows, bit c = column c), scan task's copy. Read-only for others. */
extern uint16_t scan_live[5];

#endif /* SCAN_H */
