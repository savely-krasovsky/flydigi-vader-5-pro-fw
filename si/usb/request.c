#include "usb/request.h"
#include "driver/br23.h"
#include "usb/control.h"
#include "usb/controller.h"
#include "usb/descriptor.h"
#include "usb/endpoint.h"
#include "usb/hid.h"
#include "usb/usb_state.h"

enum { REMOTE_WAKEUP = 1, TEST_MODE = 2 };
enum { SETUP_HANDLED = -1, ENDPOINT_HALT = 0, FIRST_CONFIGURATION = 1 };

/* Before the configuration only the control endpoint exists. */
static bool endpoint_exists(const UsbDevice *device, unsigned endpoint)
{
    return device->state != USB_DEFAULT && (device->state != USB_ADDRESSED || !endpoint);
}

static void clear_endpoint_feature(const UsbDevice *device, uint8_t *phase,
                                   const UsbRequest *request)
{
    unsigned endpoint = request->index & USB_ENDPOINT_MASK;
    if (device->state != USB_CONFIGURED) {
        if (device->state == USB_ADDRESSED)
            *phase = USB_IDLE;
    } else if ((uint8_t)request->value == ENDPOINT_HALT) {
        if (request->index & USB_IN)
            usb_write_tx_csr(endpoint, USB_TX_CLEAR_TOGGLE);
        else
            usb_write_rx_csr(endpoint, USB_RX_CLEAR_TOGGLE);
        *phase = USB_IDLE;
    }
}

static void endpoint_request(UsbDevice *device, uint8_t *phase, const UsbRequest *request)
{
    uint8_t *buffer = device->buffer;
    bool exists = endpoint_exists(device, request->index & USB_ENDPOINT_MASK);
    switch (request->request) {
        case USB_CLEAR_FEATURE:
            if (exists)
                clear_endpoint_feature(device, phase, request);
            else
                *phase = USB_STALL;
            break;
        case USB_GET_STATUS:
            if (exists) {
                buffer[0] = 0;
                buffer[1] = 0;
                usb_stage(device, request->length, buffer, 2);
            } else
                *phase = USB_STALL;
            break;
        case USB_SET_FEATURE:
            if (!exists)
                *phase = USB_STALL;
            else if (device->state == USB_ADDRESSED || device->state == USB_CONFIGURED)
                *phase = USB_IDLE;
            break;
        default:
            break;
    }
}

static void set_address(UsbDevice *device, uint8_t *phase, const UsbRequest *request)
{
    enum { ADDRESSES = 128 };
    if (device->state == USB_CONFIGURED || (uint8_t)request->value == ADDRESSES)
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
}

static void set_configuration(uint8_t *phase, const UsbRequest *request)
{
    /* The selected port changes state, but the IRQ device
     * still handles the status stage. */
    UsbDevice *active = &usb_state.workspace->device;
    if (request->index || request->length || active->state == USB_DEFAULT) {
        *phase = USB_STALL;
        return;
    }
    switch ((uint8_t)request->value) {
        case 0:
            *phase = USB_IDLE;
            active->state = USB_ADDRESSED;
            for (unsigned endpoint = 1; endpoint <= USB_ENDPOINTS; endpoint++)
                USB_CONTROL |= USB_EP_DISABLE(endpoint);
            break;
        case FIRST_CONFIGURATION:
            *phase = USB_IDLE;
            active->state = USB_CONFIGURED;
            break;
        default:
            *phase = USB_STALL;
            break;
    }
}

static void device_request(UsbDevice *device, uint8_t *phase, const UsbRequest *request)
{
    uint8_t *buffer = device->buffer;
    switch (request->request) {
        case USB_SET_ADDRESS:
            set_address(device, phase, request);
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
        case USB_SET_CONFIGURATION:
            set_configuration(phase, request);
            break;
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
        default:
            break;
    }
}

void usb_dispatch_setup(UsbDevice *device, uint8_t *phase)
{
    usb_control_read((uint8_t *)&usb_state.workspace->request, sizeof(UsbRequest));
    /* The setup filter may redirect the port. The recipient remains
     * latched, but the fallback handler uses the current workspace. */
    int recipient = usb_state.workspace->request.type & USB_RECIPIENT_MASK;
    *phase = USB_STALL;
    if (device->setup && device->setup(device, &usb_state.workspace->request))
        recipient = SETUP_HANDLED;
    switch (recipient) {
        case USB_TO_DEVICE:
            device_request(device, phase, &usb_state.workspace->request);
            break;
        case USB_TO_INTERFACE: {
            UsbWorkspace *usb = usb_state.workspace;
            uint8_t index = usb->request.index;
            if (index < USB_INTERFACES && usb->handlers[index])
                usb->handlers[index](device, &usb->request);
            break;
        }
        case USB_TO_ENDPOINT:
            endpoint_request(device, phase, &usb_state.workspace->request);
            break;
        default:
            break;
    }
}
