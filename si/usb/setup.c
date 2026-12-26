#include "usb/interface.h"
#include "reconstruction/ram.h"
#include "usb/control.h"
#include "usb/hid.h"
#include <string.h>

enum { HID_GET_REPORT = 1, HID_GET_IDLE = 2, HID_SET_REPORT = 9, HID_SET_IDLE = 10 };
enum { HID_INPUT = 1, HID_FEATURE = 3 };
enum { XINPUT_CAPABILITIES = 1, XINPUT_COMPAT_ID = 0x90, COMPOSITE_PROBE = 187 };

static const uint8_t vibration_capabilities[] = {0, 8, 0, 255, 255, 0, 0, 0};
static const uint8_t input_capabilities[] = {0,    20,  0xff, 0xf7, 255, 255, 0xc0, 255, 0xc0, 255,
                                             0xc0, 255, 0xc0, 255,  0,   0,   0,    0,   0,    0};
/* Microsoft OS 1.0 extended compatible ID, one interface, no sub-ID. */
static const uint8_t xinput_compatible_id[40] = {
    [0] = 40, [5] = 1, [6] = 4, [8] = 1, [17] = 1, [18] = 'X', 'U', 'S', 'B', '1', '0'};
static const uint8_t hid_input_reply[] = {1, 1, 0, 1, 0, 0, 9, 0, 0xc0};
static const uint8_t hid_feature_reply[USB_CONTROL_PACKET] = {
    0x21, 0x26, 2, 15,   0,    0,    0,    0,    0xc0, 0,    2,    0x15, 0,    0x26, 255,  0,
    9,    0xc5, 9, 0xc4, 0x95, 2,    0x75, 8,    0x81, 2,    5,    8,    9,    0x43, 0x15, 0,
    0x26, 255,  0, 0x35, 0,    0x46, 255,  0,    0x75, 8,    0x95, 1,    0x91, 0x82, 9,    0x44,
    0x91, 0x82, 9, 0x45, 0x91, 0x82, 9,    0x46, 0x91, 0x82, 5,    12,   9,    0,    0x15, 0x80};

static void vendor_request(UsbDevice *device, const UsbRequest *request)
{
    const uint8_t *data;
    unsigned size;
    if (request->request == XINPUT_CAPABILITIES && request->value >> 8 == 0) {
        data = vibration_capabilities;
        size = sizeof vibration_capabilities;
    } else if (request->request == XINPUT_CAPABILITIES && request->value >> 8 == 1) {
        data = input_capabilities;
        size = sizeof input_capabilities;
    } else if (request->request == XINPUT_COMPAT_ID && controller.mode == MODE_XINPUT) {
        data = xinput_compatible_id;
        size = sizeof xinput_compatible_id;
    } else {
        device->phase = USB_STALL;
        return;
    }
    uint8_t count = request->length;
    if (count > size)
        count = size;
    usb_stage(device, request->length, data, count);
}

static void class_request(UsbDevice *device, const UsbRequest *request)
{
    unsigned size;
    switch (request->request) {
        case HID_GET_REPORT:
            /* The full template is copied even on a short host read. */
            if (request->value >> 8 == HID_INPUT) {
                size = sizeof hid_input_reply;
                memcpy(device->buffer, hid_input_reply, size);
            } else if (request->value >> 8 == HID_FEATURE) {
                size = sizeof hid_feature_reply;
                memcpy(device->buffer, hid_feature_reply, size);
            } else {
                device->phase = USB_IDLE;
                return;
            }
            usb_stage(device, request->length, device->buffer, size);
            break;
        case HID_GET_IDLE:
            device->buffer[0] = 0;
            usb_stage(device, request->length, device->buffer, 1);
            break;
        case HID_SET_REPORT:
            device->phase = USB_DATA_OUT;
            hid_expect_report(device);
            break;
        case HID_SET_IDLE:
            device->phase = USB_IDLE;
            break;
    }
}

static void get_descriptor(UsbDevice *device, const UsbRequest *request, bool primary)
{
    unsigned interface = request->index;
    unsigned length = hid_descriptor_length(interface);
    switch (request->value >> 8) {
        case USB_DESC_HID: {
            const uint8_t *config =
                controller.mode == MODE_XINPUT ? xinput_interfaces : hid_interface;
            uint8_t *descriptor = usb_stage(device, request->length, config + 9, 9);
            descriptor[7] = length;
            descriptor[8] = length >> 8;
            break;
        }
        case USB_DESC_REPORT:
            if (primary && controller.mode == MODE_USB_COMPOSITE) {
                if (request->length == COMPOSITE_PROBE) {
                    controller.mode_hold = 0;
                    length = 0;
                } else {
                    controller.flags |= PEER_LINKED;
                    controller.mode_hold = 2;
                }
            }
            usb_stage(device, request->length, hid_descriptor(interface), length);
            break;
    }
}

static unsigned setup(UsbDevice *device, UsbRequest *request, bool primary)
{
    switch (request->type & USB_TYPE_MASK) {
        case USB_VENDOR:
            vendor_request(device, request);
            break;
        case USB_CLASS:
            class_request(device, request);
            break;
        case USB_STANDARD:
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
                    if (request->length)
                        device->phase = USB_STALL;
                    else if (device->state == USB_CONFIGURED) {
                        device->buffer[0] = 0;
                        usb_stage(device, request->length, device->buffer, 1);
                    } else if (device->state == USB_ADDRESSED || device->state == USB_DEFAULT)
                        device->phase = USB_STALL;
                    break;
                case USB_SET_INTERFACE:
                    if (device->state == USB_CONFIGURED || device->state == USB_ADDRESSED ||
                        device->state == USB_DEFAULT)
                        device->phase = USB_STALL;
                    break;
            }
            break;
    }
    return 0;
}

unsigned hid_setup(UsbDevice *device, UsbRequest *request)
{
    return setup(device, request, true);
}

unsigned hid_aux_setup(UsbDevice *device, UsbRequest *request)
{
    return setup(device, request, false);
}
