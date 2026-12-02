/*
 * Task and queue skeleton (archived-docs/20261202/spec/tasks.md): static storage, creation order, stub task bodies.
 *
 * SPDX-License-Identifier: MIT
 */
#include "app.h"
#include "platform.h"

TaskHandle_t usb_task_handle;
TaskHandle_t key_task_handle;
TaskHandle_t scan_task_handle;
QueueHandle_t matrix_queue;
QueueHandle_t hid_report_queue;

static StaticTask_t usb_tcb, key_tcb, scan_tcb;
static StackType_t usb_stack[USB_TASK_STACK_WORDS];
static StackType_t key_stack[KEY_TASK_STACK_WORDS];
static StackType_t scan_stack[SCAN_TASK_STACK_WORDS];

static StaticQueue_t matrix_queue_ctl, hid_report_queue_ctl;
static uint8_t matrix_queue_buf[MATRIX_QUEUE_DEPTH * sizeof(row_event_t)];
static uint8_t hid_report_queue_buf[HID_REPORT_QUEUE_DEPTH * sizeof(hid_report_item_t)];

_Static_assert(sizeof(row_event_t) == 3u, "row event is 3 bytes (tasks.md)");
_Static_assert(sizeof(hid_report_item_t) == 42u, "report queue item is 42 bytes (tasks.md)");

/* ---- Stubs: block forever until the module that owns the task replaces them ---------------------- */

static void block_forever(void)
{
    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

__attribute__((weak)) void usb_task(void *arg)
{
    (void)arg;
    block_forever();
}

__attribute__((weak)) void key_task(void *arg)
{
    (void)arg;
    block_forever();
}

__attribute__((weak)) void scan_task(void *arg)
{
    (void)arg;
    block_forever();
}

__attribute__((weak)) void usb_device_init(void) {}
__attribute__((weak)) void report_state_clear(void) {}

/* ---- Creation, in tasks.md "Startup order" ------------------------------------------------------- */

static void *must(void *handle)
{
    if (handle == NULL) {
        platform_reset();
    }
    return handle;
}

void app_create_tasks(void)
{
    /* 3. USB init: report queue, device stack, USB task, report state. */
    hid_report_queue = must(xQueueCreateStatic(HID_REPORT_QUEUE_DEPTH, sizeof(hid_report_item_t),
                                               hid_report_queue_buf, &hid_report_queue_ctl));
    usb_device_init();
    usb_task_handle = must(xTaskCreateStatic(usb_task, "usb", USB_TASK_STACK_WORDS, NULL, TASK_PRIO_DEFAULT,
                                             usb_stack, &usb_tcb));
    report_state_clear();

    /* 4. Matrix event queue. */
    matrix_queue = must(xQueueCreateStatic(MATRIX_QUEUE_DEPTH, sizeof(row_event_t), matrix_queue_buf,
                                           &matrix_queue_ctl));

    /* 5. Key task, then scan task. All three at priority 2: the scan task, created last, runs first. */
    key_task_handle = must(xTaskCreateStatic(key_task, "key", KEY_TASK_STACK_WORDS, NULL, TASK_PRIO_DEFAULT,
                                             key_stack, &key_tcb));
    scan_task_handle = must(xTaskCreateStatic(scan_task, "scan", SCAN_TASK_STACK_WORDS, NULL,
                                              TASK_PRIO_DEFAULT, scan_stack, &scan_tcb));
}
