/*
 * The USB task (tasks.md "USB task loop", usb.md 9) and the device stack's glue: init, the USB interrupt, TinyUSB
 * callbacks, battery teardown/bring-up (usb.md 9.3), suspend/resume/remote wakeup (usb.md 10), and the channel
 * dispatch (keyboard LEDs, PFU vendor, Vial).
 *
 * SPDX-License-Identifier: MIT
 */
#include <string.h>

#include "app.h"
#include "cm0plus.h"
#include "gpio.h"
#include "platform.h"
#include "stm32l072_regs.h"

#include "tusb.h"
#include "device/dcd.h"

#include "hid_class.h"
#include "indicators.h"
#include "kuv_os.h"
#include "output.h"
#include "pfu_channel.h"
#include "report_pipeline.h"
#include "settings_needs.h"
#include "usb_descriptors.h"
#include "usb_state.h"

#if !defined(IKAROSU_VARIANT_RECOVERY)
#include "ikarosu_tide.h"
#include "keymap_store.h"
#include "vial.h"
#endif

#define USB_WAIT_MOUNTED_MS   2u
#define USB_WAIT_UNMOUNTED_MS 1u
#define USB_WAIT_BATTERY_MS   100u

static volatile bool s_mounted, s_suspended, s_rw_armed;
static bool s_torn_down;     /* device stack de-initialised on battery */
static bool s_leds_off_prev; /* no-host LED suspension state last seen (usb.md 9.4) */

/* ---- state for other modules (usb_state.h) ----------------------------------------------------------- */

bool usb_state_mounted(void) { return s_mounted; }
bool usb_state_suspended(void) { return s_suspended; }
bool usb_state_remote_wakeup_armed(void) { return s_rw_armed; }

static bool power_saving_setting(void)
{
#if defined(IKAROSU_VARIANT_RECOVERY)
    return settings_power_saving();
#else
    return false; /* main: USB wake, never power-save on USB power */
#endif
}

bool usb_power_saving_applies(void)
{
    if (!power_saving_setting() || output_on_battery() || output_is_bluetooth()) {
        return false;
    }
    return !s_mounted || (s_suspended && !s_rw_armed);
}

bool usb_power_saving_leds_off(void)
{
    return power_saving_setting() && (!s_mounted || s_suspended) && !output_on_battery() &&
           !output_is_bluetooth() && output_hybrid_powered();
}

/* The scan module's power-saving input (scan.h scan_hook_usb_idle; recovery only): the host is absent (not
 * mounted, or suspended without remote wakeup armed). */
bool scan_hook_usb_idle(void) { return !s_mounted || (s_suspended && !s_rw_armed); }

/* ---- device stack init, interrupt, event hook -------------------------------------------------------- */

static void stack_init(void)
{
    nvic_set_priority(IRQ_USB, IRQ_PRIO_USB); /* written before the driver enables the IRQ */
    const tusb_rhport_init_t init = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL};
    (void)tusb_init(0, &init); /* D+ pull-up on: the host sees the device attach */
}

/* tasks.md startup 3: between creating the report queue and creating the USB task. */
void usb_device_init(void) { stack_init(); }

void USB_IRQHandler(void) { tud_int_handler(0); }

/* Every device-stack event wakes the USB task, from the interrupt or from a task (usb.md 9.2). */
void tud_event_hook_cb(uint8_t rhport, uint32_t eventid, bool in_isr)
{
    (void)rhport;
    (void)eventid;
    if (!usb_task_handle) {
        return;
    }
    if (in_isr) {
        BaseType_t woken = pdFALSE;
        vTaskNotifyGiveFromISR(usb_task_handle, &woken);
        portYIELD_FROM_ISR(woken);
    } else {
        xTaskNotifyGive(usb_task_handle);
    }
}

/* ---- descriptors (usb.md 4) --------------------------------------------------------------------------- */

uint8_t const *tud_descriptor_device_cb(void) { return usb_desc_device(); }

uint8_t const *tud_descriptor_configuration_cb(uint8_t index)
{
    uint16_t len;
    (void)index;
    return usb_desc_configuration(&len);
}

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    (void)langid;
    return usb_desc_string(index, hidc_ctrl.h) ? hidc_ctrl.h : NULL; /* shares the control buffer */
}

#if !defined(IKAROSU_VARIANT_RECOVERY)
static uint8_t s_vial_reply[VIAL_REPORT_LEN];
static bool s_vial_pending; /* a Vial reply waits for EP 0x85 (usb.md 7.3) */
#endif

/* ---- mount, suspend, resume (usb.md 10) ---------------------------------------------------------------- */

/* Replies queued before a bus reset or an unplug answer a host that is gone: dropped on both edges, so the
 * first request after re-enumeration is handled and not answered with a stale reply (Vial) or preceded by
 * unasked replies (PFU). A pending E0 handoff is kept. */
static void drop_stale_replies(void)
{
    pfu_channel_drop_replies();
#if !defined(IKAROSU_VARIANT_RECOVERY)
    s_vial_pending = false;
#endif
}

void tud_mount_cb(void)
{
    drop_stale_replies();
    s_mounted = true;
    s_suspended = false;
    (void)indicators_refresh(kuv_now()); /* LEDs resume at once (deliberate difference) */
    report_resync();
}

void tud_umount_cb(void)
{
    s_mounted = false;
    drop_stale_replies();
}

void tud_suspend_cb(bool remote_wakeup_en)
{
    s_rw_armed = remote_wakeup_en;
    s_suspended = true;
    (void)indicators_refresh(kuv_now()); /* both pins low */
}

void tud_resume_cb(void)
{
    s_rw_armed = false;
    s_suspended = false;
    (void)indicators_refresh(kuv_now());
    report_resync();
    if (scan_task_handle) {
        xTaskNotifyGive(scan_task_handle); /* it may be waiting in power-saving mode */
    }
}

/* ---- channels -------------------------------------------------------------------------------------------- */

#if !defined(IKAROSU_VARIANT_RECOVERY)

/* usb.md 7.3: the reply leaves as soon as EP 0x85 is free; only then is EP 0x06 re-armed. */
static void vial_flush(void)
{
    if (s_vial_pending && hidc_ready(ITF_VIAL) && hidc_send(ITF_VIAL, s_vial_reply, VIAL_REPORT_LEN)) {
        s_vial_pending = false;
        hidc_out_resume(ITF_VIAL);
    }
    tide_flush_events(kuv_now());
}

void vial_hook_reset(void)
{
    platform_hook_pre_reset(PLATFORM_RESET_REBOOT); /* radio record sealed (usb.md 7.5 sub 0x05) */
    platform_reboot();
}
#endif

bool usb_app_output_blocked(uint8_t itf)
{
#if !defined(IKAROSU_VARIANT_RECOVERY)
    return itf == ITF_VIAL && s_vial_pending;
#else
    (void)itf;
    return false;
#endif
}

bool usb_app_output(uint8_t itf, uint8_t report_id, uint8_t type, const uint8_t *buf, uint16_t len)
{
    (void)report_id;
    switch (itf) {
    case ITF_KEYBOARD: /* host LED state (indicators.md 3) */
        if (type == HID_RTYPE_OUTPUT && len >= 1u) {
            indicators_set_host_leds(buf[0]);
            (void)indicators_refresh(kuv_now());
        }
        return true;
    case ITF_VENDOR:
        pfu_channel_request(buf, len, kuv_now());
        return true;
#if !defined(IKAROSU_VARIANT_RECOVERY)
    case ITF_VIAL:
        if (len < VIAL_REPORT_LEN || s_vial_pending) {
            return !s_vial_pending; /* shorter requests are ignored */
        }
        if (vial_handle(buf, s_vial_reply, kuv_now())) {
            s_vial_pending = true;
        }
        vial_flush();
        return !s_vial_pending; /* held off (NAK) until the reply has been handed to EP 0x85 */
#endif
    default:
        return true;
    }
}

uint16_t usb_app_get_report(uint8_t itf, uint8_t report_id, uint8_t type, uint8_t *buf, uint16_t max)
{
    if (type != HID_RTYPE_INPUT) {
        return 0;
    }
    return report_get(itf, report_id, buf, max, kuv_now());
}

void usb_app_in_complete(uint8_t itf)
{
    if (itf == ITF_VENDOR) {
        pfu_channel_flush();
    }
#if !defined(IKAROSU_VARIANT_RECOVERY)
    if (itf == ITF_VIAL) {
        vial_flush();
    }
#endif
}

/* PFU channel platform hooks */
uint8_t pfu_hook_dip(void) { return dip_read_all(); }
bool pfu_hook_ep_ready(void) { return tud_mounted() && hidc_ready(ITF_VENDOR); }
bool pfu_hook_send(const uint8_t report[64]) { return hidc_send(ITF_VENDOR, report, 64); }

#if !defined(IKAROSU_VARIANT_RECOVERY)
/* bada-tide nonces: the STM32L072 true random number generator, clocked from HSI48 (USB runs on it). */
int ikarosu_random(uint8_t *out, unsigned n)
{
    RCC->AHBENR |= RCC_AHBENR_RNGEN;
    RNG->CR |= RNG_CR_RNGEN;
    while (n) {
        uint32_t spins = 0;
        while (!(RNG->SR & RNG_SR_DRDY)) {
            if (++spins > 100000u || (RNG->SR & (RNG_SR_SECS | RNG_SR_CECS))) {
                return 0;
            }
        }
        uint32_t v = RNG->DR;
        unsigned k = n < 4u ? n : 4u;
        memcpy(out, &v, k);
        out += k;
        n -= k;
    }
    return 1;
}
#endif

/* ---- battery and USB power (usb.md 9.3) ------------------------------------------------------------ */

static void teardown(void)
{
    nvic_disable(IRQ_USB);
    dcd_event_bus_signal(0, DCD_EVENT_UNPLUGGED, false); /* mounted state and the unmount callback not stale */
    tud_task_ext(0, false);
    (void)tud_deinit(0);
    USB->CNTR = USB_CNTR_FRES | USB_CNTR_PDWN;
    RCC->APB1ENR &= ~(RCC_APB1ENR_USBEN | RCC_APB1ENR_CRSEN);
    RCC->CRRCR &= ~RCC_CRRCR_HSI48ON;
    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    SYSCFG->CFGR3 &= ~(SYSCFG_CFGR3_ENREF_HSI48 | SYSCFG_CFGR3_ENBUF_VREFINT_ADC | SYSCFG_CFGR3_ENBUF_SENSOR_ADC);
    s_mounted = false;
    s_suspended = false;
    s_rw_armed = false;
    s_torn_down = true;
    (void)indicators_refresh(kuv_now()); /* LEDs resume: the no-host suspension doesn't apply on battery */
}

static void bring_up(void)
{
    SYSCFG->CFGR3 |= SYSCFG_CFGR3_ENREF_HSI48;
    RCC->CRRCR |= RCC_CRRCR_HSI48ON;
    WAIT_UNTIL(RCC->CRRCR & RCC_CRRCR_HSI48RDY);
    RCC->APB1ENR |= RCC_APB1ENR_USBEN | RCC_APB1ENR_CRSEN; /* CRS keeps its configuration */
    stack_init();
    s_torn_down = false;
}

/* Returns the wait (ms) when the stack is down and this pass must skip the rest, else 0. */
static uint32_t power_service(void)
{
    if (!s_torn_down && output_on_battery()) {
        teardown();
    }
    if (!s_torn_down) {
        return 0;
    }
    if (output_on_battery()) {
        return USB_WAIT_BATTERY_MS;
    }
    if (platform_core_clock_hz != PLATFORM_CORE_CLOCK_USB_HZ) {
        return USB_WAIT_UNMOUNTED_MS; /* USB never runs below 32 MHz: wait for the scan task's switch */
    }
    bring_up();
    return 0;
}

/* ---- the task --------------------------------------------------------------------------------------------- */

void usb_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t wait = power_service(); /* 1 */
        if (!wait) {
            tud_task_ext(0, false); /* 2: callbacks and class requests run here */
            s_mounted = tud_mounted();
            s_suspended = tud_suspended();
            uint32_t now = kuv_now();
            if (report_take_wakeup_request() && s_suspended) {
                (void)tud_remote_wakeup(); /* only if the host armed it and the bus is suspended */
            }
            bool leds_off = usb_power_saving_leds_off(); /* 3: no-host LED suspension */
            if (leds_off != s_leds_off_prev) {
                s_leds_off_prev = leds_off;
                (void)indicators_refresh(now);
            }
            report_usb_service(now);  /* 4 */
            pfu_channel_service(now); /* 5: may hand off to Bank 1 */
#if !defined(IKAROSU_VARIANT_RECOVERY)
            vial_flush();                /* 6: Vial reply, one tide event */
            keymap_store_service(now);   /* keymap-slot save, one word per pass */
            bool saving = settings_save_service(now); /* settings record (weak no-op until scan/hybrid provide it) */
#else
            bool saving = false;
#endif
            wait = (s_mounted && !saving) ? USB_WAIT_MOUNTED_MS : USB_WAIT_UNMOUNTED_MS;
        }
#if !defined(IKAROSU_VARIANT_RECOVERY)
        else if (output_on_battery()) {
            /* USB is shut down on battery, but the settings record still has to be saved: a profile chosen on
             * battery was otherwise lost at the next reset (power-off then USB, battery pulled). A save in
             * progress shortens the wait so the record is invalid for as short a time as possible. */
            if (settings_save_service(kuv_now())) {
                wait = 1u;
            }
        }
#endif
        (void)ulTaskNotifyTake(pdTRUE, (TickType_t)wait); /* 7 */
    }
}
