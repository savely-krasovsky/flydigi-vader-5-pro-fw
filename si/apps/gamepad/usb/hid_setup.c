#include "apps/gamepad/usb/hid_setup.h"
#include "apps/gamepad/usb/hid.h"
#include "apps/gamepad/usb/reports.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/state/mode_state.h"
#include "usb/control.h"
#include "usb/hid.h"
#include <stdbool.h>
#include <string.h>

enum { HID_GET_REPORT = 1, HID_GET_IDLE = 2, HID_SET_REPORT = 9, HID_SET_IDLE = 10 };
enum { HID_INPUT = 1, HID_FEATURE = 3 };
enum { XINPUT_CAPABILITIES = 1, XINPUT_COMPAT_ID = 0x90, COMPOSITE_PROBE = 187 };
/* XINPUT_CAPABILITIES names one of these in the high byte of wValue. */
enum { VIBRATION_CAPABILITIES = 0, INPUT_CAPABILITIES = 1 };

/* wLength is read from the setup packet again after the copy. */
static void stage_reply(UsbDevice *device, const UsbRequest *request, const uint8_t *data,
                        unsigned size)
{
    memcpy(device->buffer, data, size);
    device->cursor = device->buffer;
    unsigned length = request->length;
    device->remaining = length;
    if (length > size) {
        device->remaining = size;
        device->send_zero = 1;
    } else
        device->send_zero = 0;
}

/* XInput takes no more than the low byte of wLength asks for. */
static void stage_vendor_reply(UsbDevice *device, const UsbRequest *request, const uint8_t *data,
                               unsigned size)
{
    uint8_t requested = (uint8_t)request->length;
    stage_reply(device, request, data, requested < size ? requested : size);
    device->phase = USB_DATA_IN;
}

static void vendor_request(UsbDevice *device, const UsbRequest *request)
{
    unsigned selector = request->value >> 8;
    if (request->request == XINPUT_CAPABILITIES && selector == INPUT_CAPABILITIES)
        stage_vendor_reply(device, request, input_capabilities, sizeof input_capabilities);
    else if (request->request == XINPUT_CAPABILITIES && selector == VIBRATION_CAPABILITIES)
        stage_vendor_reply(device, request, vibration_capabilities, sizeof vibration_capabilities);
    else if (request->request == XINPUT_COMPAT_ID && mode_state()->mode == MODE_XINPUT)
        stage_vendor_reply(device, request, xinput_compatible_id, sizeof xinput_compatible_id);
    else
        device->phase = USB_STALL;
}

/* GET_REPORT copies the whole reply, however little the host asked for. */
static unsigned get_report(UsbDevice *device, const UsbRequest *request)
{
    switch (request->value >> 8) {
        case HID_FEATURE:
            stage_reply(device, request, hid_feature_reply, sizeof hid_feature_reply);
            return USB_DATA_IN;
        case HID_INPUT:
            stage_reply(device, request, hid_input_reply, sizeof hid_input_reply);
            return USB_DATA_IN;
        default:
            return USB_IDLE;
    }
}

static void class_request(UsbDevice *device, const UsbRequest *request)
{
    uint8_t *buffer = device->buffer;
    switch (request->request) {
        case HID_GET_REPORT:
            device->phase = get_report(device, request);
            break;
        case HID_GET_IDLE:
            buffer[0] = 0;
            usb_stage(device, request->length, buffer, 1);
            break;
        case HID_SET_REPORT:
            device->phase = USB_DATA_OUT;
            hid_expect_report(device);
            break;
        case HID_SET_IDLE:
            device->phase = USB_IDLE;
            break;
        default:
            break;
    }
}

static void hid_class_descriptor(UsbDevice *device, const UsbRequest *request)
{
    /* The HID descriptor follows that of the interface. */
    enum { INTERFACE_SIZE = 9, HID_SIZE = 9, REPORT_LENGTH = 7 };
    const uint8_t *config = mode_state()->mode == MODE_XINPUT ? xinput_interfaces : hid_interface;
    uint8_t *descriptor = usb_stage(device, request->length, config + INTERFACE_SIZE, HID_SIZE);
    /* Each byte uses the interface still present after staging. */
    descriptor[REPORT_LENGTH] = hid_descriptor_length(request->index);
    descriptor[REPORT_LENGTH + 1] = hid_descriptor_length(request->index) >> 8;
}

/* Only the primary interface interprets the composite report probe. */
static void report_descriptor(UsbDevice *device, const UsbRequest *request, bool primary)
{
    unsigned length = 0;
    if (primary && hid_has_auxiliary_interface()) {
        if (request->length == COMPOSITE_PROBE) {
            mode_state_set_hold(0);
        } else {
            link_flags_set(PEER_LINKED);
            mode_state_set_hold(2);
            length = hid_descriptor_length(request->index);
        }
    } else
        length = hid_descriptor_length(request->index);
    usb_stage(device, request->length, hid_descriptor(request->index), length);
}

static void get_descriptor(UsbDevice *device, const UsbRequest *request, bool primary)
{
    switch (request->value >> 8) {
        case USB_DESC_HID:
            hid_class_descriptor(device, request);
            break;
        case USB_DESC_REPORT:
            report_descriptor(device, request, primary);
            break;
        default:
            break;
    }
}

/* An interface has no settings to read or change before the configuration. */
static void stall_unconfigured(UsbDevice *device)
{
    if (device->state == USB_DEFAULT || device->state == USB_ADDRESSED)
        device->phase = USB_STALL;
}

static void get_interface(UsbDevice *device, const UsbRequest *request)
{
    uint8_t *buffer = device->buffer;
    if (request->length)
        device->phase = USB_STALL;
    else if (device->state == USB_CONFIGURED) {
        buffer[0] = 0;
        usb_stage(device, request->length, buffer, 1);
    } else
        stall_unconfigured(device);
}

static void standard_request(UsbDevice *device, const UsbRequest *request, bool primary)
{
    switch (request->request) {
        case USB_GET_STATUS:
            device->phase = USB_STALL;
            break;
        case USB_GET_DESCRIPTOR:
            get_descriptor(device, request, primary);
            break;
        case USB_SET_DESCRIPTOR:
            device->phase = USB_IDLE;
            break;
        case USB_GET_INTERFACE:
            get_interface(device, request);
            break;
        case USB_SET_INTERFACE:
            if (device->state == USB_CONFIGURED)
                device->phase = USB_STALL;
            else
                stall_unconfigured(device);
            break;
        default:
            break;
    }
}

static unsigned dispatch_hid(UsbDevice *device, const UsbRequest *request, bool primary)
{
    switch (request->type & USB_TYPE_MASK) {
        case USB_STANDARD:
            standard_request(device, request, primary);
            break;
        case USB_CLASS:
            class_request(device, request);
            break;
        case USB_VENDOR:
            vendor_request(device, request);
            break;
        default:
            break;
    }
    return 0;
}

unsigned hid_setup(UsbDevice *device, UsbRequest *request)
{
    return dispatch_hid(device, request, true);
}

unsigned hid_aux_setup(UsbDevice *device, UsbRequest *request)
{
    return dispatch_hid(device, request, false);
}
