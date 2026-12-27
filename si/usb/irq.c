#include "usb/bus.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "reconstruction/ram.h"
#include "usb/control.h"
#include "usb/controller.h"

enum { SUSPEND = 1, RESUME = 2, BUS_RESET = 4, ENABLE_IO = 1u << 12 };

typedef struct {
    unsigned bus, tx, rx;
} UsbInterrupts;

/* Read the latched events before sampling the interrupt enable masks. */
static UsbInterrupts snapshot(unsigned bus, unsigned tx, unsigned rx)
{
    UsbInterrupts flags;
    critical_enter();
    flags.bus = usb_read(bus);
    flags.tx = usb_read(tx);
    flags.tx |= usb_read(tx + 1) << 8;
    flags.rx = usb_read(rx);
    flags.rx |= usb_read(rx + 1) << 8;
    interrupt_unlock();
    return flags;
}

static void complete(UsbDevice *device, unsigned mask, UsbCompletion *callbacks)
{
    for (unsigned endpoint = 1; endpoint <= USB_ENDPOINTS; ++endpoint) {
        if ((mask & (1u << endpoint)) && callbacks[endpoint])
            callbacks[endpoint](device, endpoint);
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

static void control_irq(UsbDevice *device)
{
    if (device->flags & USB_APPLY_ADDRESS) {
        controller.usb->device.state = USB_ADDRESSED;
        usb_set_address(device->address);
        device->flags &= ~USB_APPLY_ADDRESS;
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
            if (status & USB_RX_READY) {
                usb_dispatch_setup(device);
                finish_setup(device);
            }
            break;
        case USB_DATA_IN:
            usb_control_tx(device);
            break;
        case USB_DATA_OUT:
            if (!(status & USB_RX_READY))
                break;
            if (device->receive) {
                unsigned phase = device->receive(device, &controller.usb->request);
                device->phase = phase;
                if (phase != USB_DATA_OUT)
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

INTERRUPT void usb_irq(void)
{
    /* BR23 synchronizes stores before reading pending interrupt sources
     * and completes the controller accesses before RTI. */
    __asm__ volatile("ssync;");
    UsbInterrupts pending = snapshot(USB_INTRUSB, USB_INTRTX, USB_INTRRX);
    UsbInterrupts enabled = snapshot(USB_INTRUSBE, USB_INTRTXE, USB_INTRRXE);
    unsigned bus = pending.bus & enabled.bus;
    unsigned tx = pending.tx & enabled.tx;
    unsigned rx = pending.rx & enabled.rx;
    /* Latched completions retain the device offset even when shutdown
     * has cleared the workspace. EP0 checks the active port separately. */
    uintptr_t base = (uintptr_t)controller.usb;
    UsbDevice *device = (UsbDevice *)(base + offsetof(UsbWorkspace, device));
    volatile uint32_t *flags = &controller.flags;
    USB_IO |= ENABLE_IO;
    if (bus & BUS_RESET) {
        usb_bus_reset(device);
        usb_read_power();
        if (*flags & USB_HOST) {
            controller.usb_idle = 0;
            usb_resume_reset();
        }
        controller.usb_idle = 0;
    }
    if (bus & RESUME) {
        usb_resume();
        controller.usb_idle = 0;
        usb_resume_reset();
    }
    if (bus & SUSPEND) {
        if (!controller.disconnect_pending || !(*flags & PEER_LINKED))
            *flags &= ~PEER_LINKED;
        usb_bus_reset(device);
        usb_suspend();
        controller.usb_idle = 1;
    }
    if ((tx & 1) && controller.usb)
        control_irq(device);
    complete(device, tx, controller.usb_tx_done);
    complete(device, rx, controller.usb_rx);
    __builtin_pi32v2_csync();
}

void usb_request_reset(void)
{
    p33_reset();
}
