#include "usb/control.h"
#include "driver/br23.h"
#include "kernel/interrupt.h"
#include "usb/controller.h"
#include "usb/endpoint.h"
#include "usb/usb_state.h"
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

unsigned usb_control_status(void)
{
    critical_enter();
    usb_select(0);
    unsigned status = usb_read(USB_CSR0);
    interrupt_unlock();
    return status;
}

void usb_control_write(unsigned command)
{
    critical_enter();
    usb_select(0);
    usb_write(USB_CSR0, command);
    interrupt_unlock();
}

void usb_ack_status(void)
{
    usb_control_write(USB_CLEAR_RX | USB_DATA_END);
}

void usb_ack_data(void)
{
    usb_control_write(USB_CLEAR_RX);
}

void usb_stall(void)
{
    usb_control_write(USB_CLEAR_RX | USB_SEND_STALL);
}

void usb_send_status(void)
{
    usb_control_write(USB_TX_READY | USB_DATA_END);
}

static void write_packet(const void *data, unsigned count)
{
    UsbEndpoints *endpoints = usb_state.endpoints[0];
    if (endpoints) {
        memcpy(endpoints->control, data, count);
        USB_COUNTS[0] = count;
    }
}

void usb_control_tx(UsbDevice *device)
{
    if (usb_control_status() & USB_TX_READY)
        return;
    if (device->remaining) {
        unsigned count = device->remaining;
        if (count > USB_CONTROL_PACKET)
            count = USB_CONTROL_PACKET;
        write_packet(device->cursor, count);
        device->cursor += count;
        device->remaining -= count;
        if (device->remaining || device->send_zero) {
            usb_control_write(USB_TX_READY);
            return;
        }
    }
    usb_send_status();
    device->phase = USB_IDLE;
}
