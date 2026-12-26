#include "usb/control.h"
#include "driver/br23.h"
#include "reconstruction/ram.h"
#include "usb/controller.h"
#include "usb/endpoint.h"
#include "usb/interface.h"

enum { REMOTE_WAKEUP = 1, TEST_MODE = 2 };

static void status_reply(UsbDevice *device, const UsbRequest *request)
{
    device->buffer[0] = device->buffer[1] = 0;
    usb_stage(device, request, device->buffer, 2);
}

static void endpoint_request(UsbDevice *device, const UsbRequest *request)
{
    unsigned endpoint = request->index & 15;
    switch (request->request) {
        case USB_GET_STATUS:
            if (device->state == USB_DEFAULT || (device->state == USB_ADDRESSED && endpoint))
                device->phase = USB_STALL;
            else
                status_reply(device, request);
            break;
        case USB_CLEAR_FEATURE:
            if (device->state == USB_DEFAULT)
                device->phase = USB_STALL;
            else if (device->state == USB_CONFIGURED) {
                if (!(uint8_t)request->value) {
                    if (request->index & USB_IN)
                        usb_write_tx_csr(endpoint, 0x40);
                    else
                        usb_write_rx_csr(endpoint, 0x80);
                    device->phase = USB_IDLE;
                }
            } else if (device->state == USB_ADDRESSED)
                device->phase = endpoint ? USB_STALL : USB_IDLE;
            break;
        case USB_SET_FEATURE:
            if (device->state == USB_DEFAULT)
                device->phase = USB_STALL;
            else if (device->state == USB_CONFIGURED)
                device->phase = USB_IDLE;
            else if (device->state == USB_ADDRESSED)
                device->phase = endpoint ? USB_STALL : USB_IDLE;
            break;
    }
}

static void device_request(UsbDevice *device, const UsbRequest *request)
{
    uint8_t value = request->value;
    switch (request->request) {
        case USB_GET_STATUS:
            if (device->state == USB_DEFAULT)
                device->phase = USB_STALL;
            else
                status_reply(device, request);
            break;
        case USB_CLEAR_FEATURE:
            if (value == TEST_MODE) {
                if (device->state >= USB_DEFAULT && device->state <= USB_CONFIGURED)
                    device->phase = USB_STALL;
                break;
            }
            /* fall through */
        case USB_SET_FEATURE:
            if (value == REMOTE_WAKEUP) {
                if (device->state == USB_ADDRESSED || device->state == USB_CONFIGURED)
                    device->phase = USB_IDLE;
                else if (device->state == USB_DEFAULT)
                    device->phase = USB_STALL;
            }
            break;
        case USB_SET_ADDRESS:
            if (device->state == USB_CONFIGURED || value == 128) {
                device->phase = USB_STALL;
                break;
            }
            if (request->index || request->length) {
                device->address = value;
                device->phase = USB_ADDRESS_PENDING;
            } else {
                device->flags |= USB_APPLY_ADDRESS;
                /* The deferred path resamples the low byte of wValue
                 * after setting the flag in the shared control block. */
                device->address = *(const volatile uint8_t *)&request->value;
                device->phase = USB_IDLE;
            }
            break;
        case USB_GET_DESCRIPTOR:
            usb_descriptor(device, request);
            break;
        case USB_GET_CONFIGURATION:
            if (device->state == USB_DEFAULT)
                device->phase = USB_STALL;
            else {
                device->buffer[0] = device->state == USB_CONFIGURED;
                usb_stage(device, request, device->buffer, 1);
            }
            break;
        case USB_SET_CONFIGURATION: {
            /* A port change redirects the configuration, but the status
             * stage still belongs to the device that received SETUP. */
            UsbDevice *active = &controller.usb->device;
            if (request->index || request->length || active->state == USB_DEFAULT)
                device->phase = USB_STALL;
            else if (value == 1) {
                device->phase = USB_IDLE;
                active->state = USB_CONFIGURED;
            } else if (!value) {
                device->phase = USB_IDLE;
                active->state = USB_ADDRESSED;
                for (unsigned ep = 1; ep <= USB_ENDPOINTS; ++ep)
                    USB_CONTROL |= USB_EP_DISABLE(ep);
            } else
                device->phase = USB_STALL;
            break;
        }
    }
}

void usb_dispatch_setup(UsbDevice *device)
{
    usb_control_read((uint8_t *)&controller.usb->request, sizeof(UsbRequest));
    UsbRequest *request = &controller.usb->request;
    unsigned recipient = request->type & 31;
    device->phase = USB_STALL;
    if (!device->setup || !device->setup(device, request)) {
        /* The setup hook can replace the workspace. The recipient remains
         * latched, but the generic handler reads the selected port. */
        UsbWorkspace *usb = controller.usb;
        request = &usb->request;
        switch (recipient) {
            case 0:
                device_request(device, request);
                break;
            case 1: {
                uint8_t index = request->index;
                if (index < USB_INTERFACES && usb->handlers[index])
                    usb->handlers[index](device, request);
                break;
            }
            case 2:
                endpoint_request(device, request);
                break;
        }
    }
}
