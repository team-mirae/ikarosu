/*
 * Tasks, queues and the contracts between them (archived-docs/20261202/spec/tasks.md). This is the interface the USB, key and
 * scan modules build on: each module provides its task body (a strong definition replaces the weak stub in
 * core/tasks.c) and uses the queues and handles declared here.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef APP_H
#define APP_H

#include <stdbool.h>
#include <stdint.h>

#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"

/* ---- Variant ------------------------------------------------------------------------------------- */

/* IKAROSU_VARIANT_MAIN (default) or IKAROSU_VARIANT_RECOVERY, set by the build (IKAROSU_VARIANT). */
#if !defined(IKAROSU_VARIANT_MAIN) && !defined(IKAROSU_VARIANT_RECOVERY)
#define IKAROSU_VARIANT_MAIN 1
#endif

/* ---- Priorities and stacks (tasks.md, Tasks) ----------------------------------------------------- */

#define TASK_PRIO_DEFAULT     2u   /* USB, key, scan */
#define TASK_PRIO_SCAN_ACTIVE 3u   /* scan task, while waiting for and doing a scan */

#define USB_TASK_STACK_WORDS  512u /* 2,048 B */
#define KEY_TASK_STACK_WORDS  384u /* 1,536 B */
#define SCAN_TASK_STACK_WORDS 256u /* 1,024 B */

/* Task entry points. core/tasks.c has weak stubs that block forever; a module defines the strong one. */
void usb_task(void *arg);
void key_task(void *arg);
void scan_task(void *arg);

/* Handles, valid once main has created the tasks (before the scheduler starts). ISRs notify through these. */
extern TaskHandle_t usb_task_handle;
extern TaskHandle_t key_task_handle;
extern TaskHandle_t scan_task_handle;

/* ---- Matrix event queue: scan task -> key task (tasks.md, Queues) ---------------------------------- */

#define MATRIX_QUEUE_DEPTH 48u

/* One row's full state, 3 bytes. info: bits 0-2 row index 0-4, bit 6 "row snapshot", bit 7 "first row
 * event of this scan". cols: bit n = column n pressed (15 bits), little-endian in two bytes. */
typedef struct {
    uint8_t info;
    uint8_t cols_lo;
    uint8_t cols_hi;
} row_event_t;

#define ROW_EVENT_ROW_MASK  0x07u
#define ROW_EVENT_SNAPSHOT  0x40u
#define ROW_EVENT_FIRST     0x80u
#define MATRIX_ROWS         5u
#define MATRIX_COLS         15u

static inline row_event_t row_event_make(unsigned row, uint16_t cols, bool first, bool snapshot)
{
    row_event_t e;
    e.info = (uint8_t)((row & ROW_EVENT_ROW_MASK) | (first ? ROW_EVENT_FIRST : 0u) |
                       (snapshot ? ROW_EVENT_SNAPSHOT : 0u));
    e.cols_lo = (uint8_t)cols;
    e.cols_hi = (uint8_t)((cols >> 8) & 0x7Fu);
    return e;
}

static inline unsigned row_event_row(const row_event_t *e) { return e->info & ROW_EVENT_ROW_MASK; }
static inline uint16_t row_event_cols(const row_event_t *e)
{
    return (uint16_t)(e->cols_lo | ((uint16_t)(e->cols_hi & 0x7Fu) << 8));
}

extern QueueHandle_t matrix_queue;

/* ---- HID report queue: report producers -> USB task (tasks.md, Queues; usb.md) --------------------- */

#if defined(IKAROSU_VARIANT_RECOVERY)
#define HID_REPORT_QUEUE_DEPTH 16u
#else
#define HID_REPORT_QUEUE_DEPTH 12u
#endif

/* 42 bytes: the report kind, then a full keyboard report (incl. the NKRO bitmap) or a consumer usage.
 * The layout of `data` belongs to the USB and key modules (usb.md, keys.md); only the size is fixed here. */
#define HID_REPORT_ITEM_SIZE 42u
typedef struct {
    uint8_t kind;
    uint8_t data[HID_REPORT_ITEM_SIZE - 1u];
} hid_report_item_t;

extern QueueHandle_t hid_report_queue;

/* ---- Startup hooks (weak no-op defaults in core/tasks.c) ----------------------------------------- */

/* tasks.md, Startup order 3: initialise the device stack between creating the report queue and creating
 * the USB task (the host sees the device attach here). */
void usb_device_init(void);

/* tasks.md, Startup order 3: clear the report state after the USB task exists. */
void report_state_clear(void);

/* Creates queues and tasks in tasks.md order. Any failure resets (deliberate difference: no hang). */
void app_create_tasks(void);

#endif /* APP_H */
