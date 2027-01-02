#include "usb/control.h"
#include "driver/usb.h"
#include <string.h>

uint8_t *usb_stage(UsbDevice *device, unsigned requested, const void *data, unsigned size)
{
    device->phase = USB_DATA_IN;
    uint8_t *buffer = device->buffer;
    device->remaining = requested;
    device->cursor = buffer;
    if (device->remaining > size) {
        device->remaining = size;
        device->send_zero = 1;
    } else {
        device->send_zero = 0;
    }
    if (buffer != data && device->remaining)
        memcpy(buffer, data, device->remaining);
    return buffer;
}

void usb_control_tx(UsbDevice *device)
{
    if (usb_read_csr0(0) & CSR0P_TxPktRdy)
        return;
    if (device->remaining) {
        unsigned count = device->remaining;
        if (count > USB_CONTROL_PACKET)
            count = USB_CONTROL_PACKET;
        usb_write_ep0(0, device->cursor, count);
        device->cursor += count;
        device->remaining -= count;
        if (device->remaining || device->send_zero) {
            usb_write_csr0(0, CSR0P_TxPktRdy);
            return;
        }
    }
    usb_ep0_TxPktEnd(0);
    device->phase = USB_IDLE;
}
