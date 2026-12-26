#include "usb/control.h"
#include "driver/br23.h"
#include "usb/controller.h"
#include "usb/endpoint.h"
#include "usb/interface.h"

enum { APPLY_ADDRESS = 2, REMOTE_WAKEUP = 1 };

static void status_reply(UsbDevice *device, const UsbRequest *request)
{
    device->buffer[0] = device->buffer[1] = 0;
    usb_stage(device, request->length, device->buffer, 2);
}

static void endpoint_request(UsbDevice *device, const UsbRequest *request)
{
    unsigned endpoint = request->index & 15;
    switch (request->request) {
        case USB_GET_STATUS:
            if (device->state != USB_DEFAULT && (device->state != USB_ADDRESSED || !endpoint))
                status_reply(device, request);
            break;
        case USB_CLEAR_FEATURE:
            if (device->state == USB_CONFIGURED && !(uint8_t)request->value) {
                if (request->index & USB_IN)
                    usb_write_tx_csr(endpoint, 0x40);
                else
                    usb_write_rx_csr(endpoint, 0x80);
                device->phase = USB_IDLE;
            } else if (device->state == USB_ADDRESSED && !endpoint)
                device->phase = USB_IDLE;
            break;
        case USB_SET_FEATURE:
            if (device->state == USB_CONFIGURED || (device->state == USB_ADDRESSED && !endpoint))
                device->phase = USB_IDLE;
            break;
    }
}

static void device_request(UsbDevice *device, const UsbRequest *request)
{
    uint8_t value = request->value;
    switch (request->request) {
        case USB_GET_STATUS:
            if (device->state != USB_DEFAULT)
                status_reply(device, request);
            break;
        case USB_CLEAR_FEATURE:
        case USB_SET_FEATURE:
            if (value == REMOTE_WAKEUP &&
                (device->state == USB_ADDRESSED || device->state == USB_CONFIGURED))
                device->phase = USB_IDLE;
            break;
        case USB_SET_ADDRESS:
            if (device->state == USB_CONFIGURED || value == 128)
                break;
            device->address = value;
            if (request->index || request->length)
                device->phase = USB_ADDRESS_PENDING;
            else {
                device->flags |= APPLY_ADDRESS;
                device->phase = USB_IDLE;
            }
            break;
        case USB_GET_DESCRIPTOR:
            usb_descriptor(device, request);
            break;
        case USB_GET_CONFIGURATION:
            if (device->state != USB_DEFAULT) {
                device->buffer[0] = device->state == USB_CONFIGURED;
                usb_stage(device, request->length, device->buffer, 1);
            }
            break;
        case USB_SET_CONFIGURATION:
            if (request->index || request->length || device->state == USB_DEFAULT)
                break;
            if (value == 1) {
                device->state = USB_CONFIGURED;
                device->phase = USB_IDLE;
            } else if (!value) {
                device->state = USB_ADDRESSED;
                device->phase = USB_IDLE;
                for (unsigned ep = 1; ep <= USB_ENDPOINTS; ++ep)
                    USB_CONTROL |= USB_EP_DISABLE(ep);
            }
            break;
    }
}

static void finish_setup(UsbDevice *device)
{
    switch (device->phase) {
        case USB_IDLE:
            usb_ack_status();
            break;
        case USB_DATA_IN:
        case USB_DATA_OUT:
            usb_ack_data();
            break;
        case USB_STALL:
            device->phase = USB_IDLE;
            usb_stall();
            break;
        case USB_ADDRESS_PENDING: {
            uint8_t address = device->address;
            usb_stall();
            while (!(usb_control_status() & USB_SENT_STALL)) {
            }
            while (USB_CONTROL & 0x30000) {
            }
            USB_IO |= USB_PIN_MODE | 0x0c;
            usb_set_address(address);
            device->address = 0;
            break;
        }
    }
    if (device->phase == USB_DATA_IN)
        usb_control_tx(device);
}

static void setup_request(UsbWorkspace *usb)
{
    UsbDevice *device = &usb->device;
    UsbRequest *request = &usb->request;
    usb_control_read((uint8_t *)request, sizeof *request);
    device->phase = USB_STALL;
    unsigned recipient = request->type & 31;
    if (!device->setup || !device->setup(device, request)) {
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
    finish_setup(device);
}

void usb_control_irq(UsbWorkspace *usb)
{
    UsbDevice *device = &usb->device;
    if (device->flags & APPLY_ADDRESS) {
        device->state = USB_ADDRESSED;
        usb_set_address(device->address);
        device->flags &= ~APPLY_ADDRESS;
    }
    unsigned status = usb_control_status();
    if (status & USB_SENT_STALL) {
        usb_control_write(0);
        if (device->phase != USB_ADDRESS_PENDING)
            device->phase = USB_IDLE;
        return;
    }
    if (status & USB_SETUP_END) {
        usb_control_write(USB_CLEAR_SETUP);
        if (device->phase != USB_ADDRESS_PENDING)
            device->phase = USB_IDLE;
    }
    switch (device->phase) {
        case USB_IDLE:
            if (status & USB_RX_READY)
                setup_request(usb);
            break;
        case USB_DATA_IN:
            usb_control_tx(device);
            break;
        case USB_DATA_OUT:
            if (!(status & USB_RX_READY))
                break;
            if (device->receive) {
                device->phase = device->receive(device, &usb->request);
                if (device->phase != USB_DATA_OUT)
                    device->receive = NULL;
            } else
                device->phase = USB_IDLE;
            if (device->phase)
                usb_ack_data();
            else
                usb_ack_status();
            break;
        case USB_ADDRESS_PENDING:
            if (status & USB_RX_READY) {
                device->phase = USB_IDLE;
                usb_set_address(0);
                USB_IO &= ~USB_PIN_MODE;
            }
            break;
    }
}
