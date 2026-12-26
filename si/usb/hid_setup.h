#ifndef SI_USB_HID_SETUP_H
#define SI_USB_HID_SETUP_H

#include "usb/interface.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "usb/control.h"
#include "usb/hid.h"
#include <string.h>

enum { HID_GET_REPORT = 1, HID_GET_IDLE = 2, HID_SET_REPORT = 9, HID_SET_IDLE = 10 };
enum { HID_INPUT = 1, HID_FEATURE = 3 };
enum { XINPUT_CAPABILITIES = 1, XINPUT_COMPAT_ID = 0x90, COMPOSITE_PROBE = 187 };

enum { CLASS_REPLY, VENDOR_REPLY };

/* Derive the length from the reply array. GET_REPORT copies it in full.
 * XInput first caps the copy at the low byte of wLength. Both paths
 * reread wLength from the setup packet after the copy. */
#define HID_REPLY(target, packet, output, data, kind)                                              \
    do {                                                                                           \
        UsbDevice *ep0 = (target);                                                                 \
        const UsbRequest *setup = (packet);                                                        \
        unsigned size = sizeof(data);                                                              \
        if ((kind) == VENDOR_REPLY) {                                                              \
            uint16_t requested = setup->length;                                                    \
            uint8_t count = (uint8_t)requested < size ? requested : size;                          \
            size = count;                                                                          \
        }                                                                                          \
        memcpy((output), (data), size);                                                            \
        ep0->cursor = ep0->buffer;                                                                 \
        unsigned length = setup->length;                                                           \
        ep0->remaining = length;                                                                   \
        if (length > size) {                                                                       \
            ep0->remaining = size;                                                                 \
            ep0->send_zero = 1;                                                                    \
        } else                                                                                     \
            ep0->send_zero = 0;                                                                    \
    } while (0)

static void vendor_request(UsbDevice *device, const UsbRequest *request, uint8_t *buffer)
{
    if (request->request == XINPUT_CAPABILITIES) {
        if ((request->value >> 8) == 1) {
            HID_REPLY(device, request, buffer, catalog.input_capabilities, VENDOR_REPLY);
            device->phase = USB_DATA_IN;
        } else if ((request->value >> 8) == 0) {
            HID_REPLY(device, request, buffer, catalog.vibration_capabilities, VENDOR_REPLY);
            device->phase = USB_DATA_IN;
        } else
            device->phase = USB_STALL;
    } else if (request->request == XINPUT_COMPAT_ID && controller.mode == MODE_XINPUT) {
        HID_REPLY(device, request, buffer, catalog.xinput_compatible_id, VENDOR_REPLY);
        device->phase = USB_DATA_IN;
    } else
        device->phase = USB_STALL;
}

static inline unsigned get_report(UsbDevice *device, const UsbRequest *request, uint8_t *buffer)
{
    if (request->value >> 8 == HID_FEATURE) {
        HID_REPLY(device, request, buffer, catalog.hid_feature_reply, CLASS_REPLY);
        return USB_DATA_IN;
    }
    if (request->value >> 8 == HID_INPUT) {
        HID_REPLY(device, request, buffer, catalog.hid_input_reply, CLASS_REPLY);
        return USB_DATA_IN;
    }
    return USB_IDLE;
}

#undef HID_REPLY

static void class_request(UsbDevice *device, const UsbRequest *request, uint8_t *buffer)
{
    switch (request->request) {
        case HID_GET_REPORT:
            device->phase = get_report(device, request, buffer);
            break;
        case HID_GET_IDLE:
            buffer[0] = 0;
            usb_stage(device, request, buffer, 1);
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
    switch (request->value >> 8) {
        case USB_DESC_HID: {
            const uint8_t *config = controller.mode == MODE_XINPUT
                                        ? catalog.reports.xinput_interfaces + 9
                                        : catalog.hid_interface + 9;
            uint8_t *descriptor = usb_stage(device, request, config, 9);
            /* Each byte uses the interface still present after staging. */
            descriptor[7] = hid_descriptor_length(request->index);
            descriptor[8] = hid_descriptor_length(request->index) >> 8;
            break;
        }
        case USB_DESC_REPORT: {
            unsigned length;
            if (primary && controller.mode == MODE_USB_COMPOSITE) {
                if (request->length == COMPOSITE_PROBE) {
                    controller.mode_hold = 0;
                    length = 0;
                } else {
                    controller.flags |= PEER_LINKED;
                    controller.mode_hold = 2;
                    length = hid_descriptor_length(request->index);
                }
            } else
                length = hid_descriptor_length(request->index);
            usb_stage(device, request, hid_descriptor(request->index), length);
            break;
        }
    }
}

/* Only the primary interface interprets the composite report probe. */
static inline unsigned dispatch_hid(UsbDevice *device, UsbRequest *request, bool primary)
{
    uint8_t *buffer = device->buffer;
    switch (request->type & USB_TYPE_MASK) {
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
                    if (request->length) {
                        device->phase = USB_STALL;
                        break;
                    }
                    if (device->state == USB_CONFIGURED) {
                        buffer[0] = 0;
                        usb_stage(device, request, buffer, 1);
                        break;
                    }
                    goto check_inactive;
                case USB_SET_INTERFACE:
                    if (device->state == USB_CONFIGURED) {
                        device->phase = USB_STALL;
                        break;
                    }
                check_inactive:
                    if (device->state == USB_DEFAULT) {
                        device->phase = USB_STALL;
                        break;
                    }
                    if (device->state == USB_ADDRESSED) {
                        device->phase = USB_STALL;
                        break;
                    }
                    break;
            }
            break;
        case USB_CLASS:
            class_request(device, request, buffer);
            break;
        case USB_VENDOR:
            vendor_request(device, request, buffer);
            break;
    }
    return 0;
}

#endif
