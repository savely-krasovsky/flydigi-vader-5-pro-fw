#include "usb/request.h"
#include "driver/br23.h"
#include "usb/control.h"
#include "usb/controller.h"
#include "usb/descriptor.h"
#include "usb/endpoint.h"
#include "usb/hid.h"
#include "usb/usb_state.h"

enum { REMOTE_WAKEUP = 1, TEST_MODE = 2 };
enum {
    SETUP_HANDLED = -1,
    RECIPIENT_DEVICE = 0,
    RECIPIENT_INTERFACE = 1,
    RECIPIENT_ENDPOINT = 2,
    RECIPIENT_MASK = 31
};

static void endpoint_request(UsbDevice *device, uint8_t *phase, const UsbRequest *request)
{
    uint8_t *buffer = device->buffer;
    unsigned endpoint = request->index & 15;
    switch (request->request) {
        case USB_CLEAR_FEATURE:
            switch (device->state) {
                case USB_ADDRESSED:
                    if (endpoint) {
                        *phase = USB_STALL;
                        break;
                    }
                    *phase = USB_IDLE;
                    break;
                case USB_DEFAULT:
                    *phase = USB_STALL;
                    break;
                case USB_CONFIGURED:
                    if (!(uint8_t)request->value) {
                        if (request->index & USB_IN)
                            usb_write_tx_csr(endpoint, 0x40);
                        else
                            usb_write_rx_csr(endpoint, 0x80);
                        *phase = USB_IDLE;
                    }
                    break;
            }
            break;
        case USB_GET_STATUS:
            switch (device->state) {
                case USB_ADDRESSED:
                    if (endpoint) {
                        *phase = USB_STALL;
                        break;
                    }
                    /* fall through */
                default:
                    buffer[0] = 0;
                    buffer[1] = 0;
                    usb_stage(device, request->length, buffer, 2);
                    break;
                case USB_DEFAULT:
                    *phase = USB_STALL;
                    break;
            }
            break;
        case USB_SET_FEATURE:
            switch (device->state) {
                case USB_ADDRESSED:
                    if (endpoint) {
                        *phase = USB_STALL;
                        break;
                    }
                    *phase = USB_IDLE;
                    break;
                case USB_DEFAULT:
                    *phase = USB_STALL;
                    break;
                case USB_CONFIGURED:
                    *phase = USB_IDLE;
                    break;
            }
            break;
    }
}

static void device_request(UsbDevice *device, uint8_t *phase, const UsbRequest *request)
{
    uint8_t *buffer = device->buffer;
    switch (request->request) {
        case USB_SET_ADDRESS:
            if (device->state == USB_CONFIGURED || (uint8_t)request->value == 128)
                *phase = USB_STALL;
            else if (request->index || request->length) {
                device->address = request->value;
                *phase = USB_ADDRESS_PENDING;
            } else {
                device->flags |= USB_APPLY_ADDRESS;
                /* The deferred path resamples the low byte of wValue
                 * after setting the flag in the shared control block. */
                device->address = *(const volatile uint8_t *)&request->value;
                *phase = USB_IDLE;
            }
            break;
        case USB_CLEAR_FEATURE:
            if ((uint8_t)request->value == TEST_MODE) {
                if (device->state >= USB_DEFAULT && device->state <= USB_CONFIGURED)
                    *phase = USB_STALL;
                break;
            }
            /* fall through */
        case USB_SET_FEATURE:
            if ((uint8_t)request->value == REMOTE_WAKEUP) {
                if (device->state == USB_ADDRESSED || device->state == USB_CONFIGURED)
                    *phase = USB_IDLE;
                else if (device->state == USB_DEFAULT)
                    *phase = USB_STALL;
            }
            break;
        case USB_GET_DESCRIPTOR:
            usb_descriptor(device, phase, request);
            break;
        case USB_SET_CONFIGURATION: {
            /* The selected port changes state, but the IRQ device
             * still handles the status stage. */
            UsbDevice *active = &usb_state.workspace->device;
            if (request->index || request->length || active->state == USB_DEFAULT) {
                *phase = USB_STALL;
                break;
            }
            switch ((uint8_t)request->value) {
                case 0:
                    *phase = USB_IDLE;
                    active->state = USB_ADDRESSED;
                    USB_CONTROL |= USB_EP_DISABLE(1);
                    USB_CONTROL |= USB_EP_DISABLE(2);
                    USB_CONTROL |= USB_EP_DISABLE(3);
                    USB_CONTROL |= USB_EP_DISABLE(4);
                    break;
                case 1:
                    *phase = USB_IDLE;
                    active->state = USB_CONFIGURED;
                    break;
                default:
                    *phase = USB_STALL;
                    break;
            }
            break;
        }
        case USB_GET_CONFIGURATION:
            if (device->state == USB_DEFAULT)
                *phase = USB_STALL;
            else {
                buffer[0] = device->state == USB_CONFIGURED;
                usb_stage(device, request->length, buffer, 1);
            }
            break;
        case USB_GET_STATUS:
            if (device->state == USB_DEFAULT)
                *phase = USB_STALL;
            else {
                buffer[0] = 0;
                buffer[1] = 0;
                usb_stage(device, request->length, buffer, 2);
            }
            break;
    }
}

void usb_dispatch_setup(UsbDevice *device, uint8_t *phase)
{
    usb_control_read((uint8_t *)&usb_state.workspace->request, sizeof(UsbRequest));
    /* The setup filter may redirect the port. The recipient remains
     * latched, but the fallback handler uses the current workspace. */
    int recipient = usb_state.workspace->request.type & RECIPIENT_MASK;
    *phase = USB_STALL;
    if (device->setup && device->setup(device, &usb_state.workspace->request))
        recipient = SETUP_HANDLED;
    switch (recipient) {
        case RECIPIENT_DEVICE:
            device_request(device, phase, &usb_state.workspace->request);
            break;
        case RECIPIENT_INTERFACE: {
            UsbWorkspace *usb = usb_state.workspace;
            uint8_t index = usb->request.index;
            if (index < USB_INTERFACES && usb->handlers[index])
                usb->handlers[index](device, &usb->request);
            break;
        }
        case RECIPIENT_ENDPOINT:
            endpoint_request(device, phase, &usb_state.workspace->request);
            break;
    }
}
