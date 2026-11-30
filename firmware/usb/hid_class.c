/*
 * HID class driver for TinyUSB (usb.md 5, 6). One instance per HID interface 0-3; the interface number is the
 * instance. Runs entirely in the USB task (tud_task), so no locking.
 *
 * Differences from TinyUSB's own HID class that usb.md requires:
 *  - GET_REPORT answers with the current report contents (deliberate difference: the reference sent the ID only);
 *  - the Vial OUT endpoint (0x06) is not re-armed while a reply waits, and SET_REPORT on interface 3 is STALLed
 *    then, so no request or reply is lost (usb.md 7.3);
 *  - "ready" checks the IN endpoint of the interface a report goes out on (usb.md 8.3).
 *
 * SPDX-License-Identifier: MIT
 */
#include "hid_class.h"

#include <string.h>

#include "tusb.h"
#include "device/usbd_pvt.h"
#include "class/hid/hid.h"

#include "usb_descriptors.h"

#define HID_EP_BUF 64u /* also the largest SET_REPORT accepted (usb.md 11) */

typedef struct {
    uint8_t ep_in, ep_out;
    uint8_t protocol, idle;
    bool out_armed;
    const uint8_t *hid_desc; /* the 9-byte HID descriptor inside the configuration descriptor */
} hidc_itf_t;

static hidc_itf_t s_itf[ITF_COUNT];
static uint8_t s_rhport;

/* IN buffers: 8, 32, 64, 32 bytes (usb.md 5); OUT: 64 for interfaces 2 and 3; one control buffer. */
CFG_TUSB_MEM_ALIGN static uint8_t s_in0[8];
CFG_TUSB_MEM_ALIGN static uint8_t s_in1[32];
CFG_TUSB_MEM_ALIGN static uint8_t s_in2[64];
CFG_TUSB_MEM_ALIGN static uint8_t s_in3[32];
CFG_TUSB_MEM_ALIGN static uint8_t s_out2[HID_EP_BUF];
CFG_TUSB_MEM_ALIGN static uint8_t s_out3[HID_EP_BUF];
CFG_TUSB_MEM_ALIGN static uint8_t s_ctrl[HID_EP_BUF];

static uint8_t *in_buf(uint8_t itf, uint16_t *size)
{
    switch (itf) {
    case 0: *size = sizeof s_in0; return s_in0;
    case 1: *size = sizeof s_in1; return s_in1;
    case 2: *size = sizeof s_in2; return s_in2;
    default: *size = sizeof s_in3; return s_in3;
    }
}

static uint8_t *out_buf(uint8_t itf) { return itf == ITF_VENDOR ? s_out2 : s_out3; }

static bool arm_out(uint8_t itf)
{
    hidc_itf_t *p = &s_itf[itf];
    if (!p->ep_out || p->out_armed) {
        return true;
    }
    if (!usbd_edpt_xfer(s_rhport, p->ep_out, out_buf(itf), HID_EP_BUF, false)) {
        return false;
    }
    p->out_armed = true;
    return true;
}

/* ---- API --------------------------------------------------------------------------------------------- */

bool hidc_ready(uint8_t itf)
{
    return itf < ITF_COUNT && tud_ready() && s_itf[itf].ep_in && !usbd_edpt_busy(s_rhport, s_itf[itf].ep_in);
}

bool hidc_send(uint8_t itf, const void *buf, uint16_t len)
{
    if (!hidc_ready(itf)) {
        return false;
    }
    uint16_t size;
    uint8_t *b = in_buf(itf, &size);
    if (len > size) {
        len = size;
    }
    memcpy(b, buf, len);
    return usbd_edpt_xfer(s_rhport, s_itf[itf].ep_in, b, len, false);
}

uint8_t hidc_protocol(uint8_t itf) { return itf < ITF_COUNT ? s_itf[itf].protocol : HID_PROTOCOL_REPORT_MODE; }

void hidc_out_resume(uint8_t itf)
{
    if (itf < ITF_COUNT && tud_ready()) {
        (void)arm_out(itf);
    }
}

/* ---- class driver ---------------------------------------------------------------------------------- */

static void hidc_init(void) { memset(s_itf, 0, sizeof s_itf); }

static bool hidc_deinit(void) { return true; }

static void hidc_reset(uint8_t rhport)
{
    (void)rhport;
    memset(s_itf, 0, sizeof s_itf);
}

static uint16_t hidc_open(uint8_t rhport, tusb_desc_interface_t const *d, uint16_t max_len)
{
    TU_VERIFY(d->bInterfaceClass == TUSB_CLASS_HID && d->bInterfaceNumber < ITF_COUNT, 0);
    uint16_t len = (uint16_t)(sizeof(tusb_desc_interface_t) + sizeof(tusb_hid_descriptor_hid_t) +
                              d->bNumEndpoints * sizeof(tusb_desc_endpoint_t));
    TU_VERIFY(max_len >= len, 0);
    hidc_itf_t *p = &s_itf[d->bInterfaceNumber];
    const uint8_t *desc = tu_desc_next(d);
    TU_VERIFY(tu_desc_type(desc) == HID_DESC_TYPE_HID, 0);
    p->hid_desc = desc;
    desc = tu_desc_next(desc);
    TU_VERIFY(usbd_open_edpt_pair(rhport, desc, d->bNumEndpoints, TUSB_XFER_INTERRUPT, &p->ep_out, &p->ep_in), 0);
    p->protocol = HID_PROTOCOL_REPORT_MODE; /* after every reset / configuration */
    p->idle = 0;
    p->out_armed = false;
    s_rhport = rhport;
    if (p->ep_out) {
        (void)arm_out(d->bInterfaceNumber);
    }
    return len;
}

static bool hidc_control(uint8_t rhport, uint8_t stage, tusb_control_request_t const *req)
{
    TU_VERIFY(req->bmRequestType_bit.recipient == TUSB_REQ_RCPT_INTERFACE);
    uint8_t itf = (uint8_t)req->wIndex;
    TU_VERIFY(itf < ITF_COUNT && s_itf[itf].hid_desc);
    hidc_itf_t *p = &s_itf[itf];

    if (req->bmRequestType_bit.type == TUSB_REQ_TYPE_STANDARD) {
        if (stage != CONTROL_STAGE_SETUP || req->bRequest != TUSB_REQ_GET_DESCRIPTOR) {
            return stage != CONTROL_STAGE_SETUP; /* nothing to do after setup; other standard requests: STALL */
        }
        uint8_t type = tu_u16_high(req->wValue);
        if (type == HID_DESC_TYPE_HID) {
            return tud_control_xfer(rhport, req, (void *)(uintptr_t)p->hid_desc, p->hid_desc[0]);
        }
        if (type == HID_DESC_TYPE_REPORT) {
            uint16_t n;
            const uint8_t *r = usb_desc_report(itf, &n);
            return r && tud_control_xfer(rhport, req, (void *)(uintptr_t)r, n);
        }
        return false;
    }
    TU_VERIFY(req->bmRequestType_bit.type == TUSB_REQ_TYPE_CLASS);

    switch (req->bRequest) {
    case HID_REQ_CONTROL_GET_REPORT:
        if (stage == CONTROL_STAGE_SETUP) {
            uint16_t max = req->wLength < HID_EP_BUF ? req->wLength : HID_EP_BUF;
            uint16_t n = usb_app_get_report(itf, tu_u16_low(req->wValue), tu_u16_high(req->wValue), s_ctrl, max);
            return n && tud_control_xfer(rhport, req, s_ctrl, n);
        }
        return true;
    case HID_REQ_CONTROL_SET_REPORT:
        if (stage == CONTROL_STAGE_SETUP) {
            if (req->wLength > HID_EP_BUF || usb_app_output_blocked(itf)) {
                return false;
            }
            return tud_control_xfer(rhport, req, s_ctrl, req->wLength);
        }
        if (stage == CONTROL_STAGE_ACK) {
            uint8_t id = tu_u16_low(req->wValue), type = tu_u16_high(req->wValue);
            const uint8_t *b = s_ctrl;
            uint16_t n = req->wLength;
            if (id != 0 && n >= 2u && b[0] == id) { /* the report ID byte is stripped */
                b++;
                n--;
            }
            (void)usb_app_output(itf, id, type, b, n);
        }
        return true;
    case HID_REQ_CONTROL_SET_IDLE:
        if (stage == CONTROL_STAGE_SETUP) {
            p->idle = tu_u16_high(req->wValue); /* stored, otherwise ignored */
            return tud_control_status(rhport, req);
        }
        return true;
    case HID_REQ_CONTROL_GET_IDLE:
        return stage != CONTROL_STAGE_SETUP || tud_control_xfer(rhport, req, &p->idle, 1);
    case HID_REQ_CONTROL_GET_PROTOCOL:
        return stage != CONTROL_STAGE_SETUP || tud_control_xfer(rhport, req, &p->protocol, 1);
    case HID_REQ_CONTROL_SET_PROTOCOL:
        if (stage == CONTROL_STAGE_SETUP) {
            return tud_control_status(rhport, req);
        }
        if (stage == CONTROL_STAGE_ACK) {
            p->protocol = (uint8_t)req->wValue;
        }
        return true;
    default:
        return false;
    }
}

static bool hidc_xfer(uint8_t rhport, uint8_t ep, xfer_result_t result, uint32_t bytes)
{
    (void)rhport;
    for (uint8_t itf = 0; itf < ITF_COUNT; itf++) {
        hidc_itf_t *p = &s_itf[itf];
        if (ep == p->ep_in && p->ep_in) {
            usb_app_in_complete(itf);
            return true;
        }
        if (ep == p->ep_out && p->ep_out) {
            p->out_armed = false;
            bool rearm = true;
            if (result == XFER_RESULT_SUCCESS) { /* interrupt OUT: report ID 0, type Output */
                rearm = usb_app_output(itf, 0, HID_RTYPE_OUTPUT, out_buf(itf), (uint16_t)bytes);
            }
            if (rearm) {
                (void)arm_out(itf);
            }
            return true;
        }
    }
    return false;
}

static const usbd_class_driver_t HIDC_DRIVER = {
#if CFG_TUSB_DEBUG >= 2
    .name = "IKHID",
#endif
    .init = hidc_init,
    .deinit = hidc_deinit,
    .reset = hidc_reset,
    .open = hidc_open,
    .control_xfer_cb = hidc_control,
    .xfer_cb = hidc_xfer,
    .xfer_isr = NULL,
    .sof = NULL,
};

usbd_class_driver_t const *usbd_app_driver_get_cb(uint8_t *driver_count)
{
    *driver_count = 1;
    return &HIDC_DRIVER;
}
