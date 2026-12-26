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

void usb_resume_reset(void)
{
    p33_reset();
}

INTERRUPT void usb_irq(void)
{
    UsbInterrupts pending = snapshot(USB_INTRUSB, USB_INTRTX, USB_INTRRX);
    UsbInterrupts enabled = snapshot(USB_INTRUSBE, USB_INTRTXE, USB_INTRRXE);
    unsigned bus = pending.bus & enabled.bus;
    unsigned tx = pending.tx & enabled.tx;
    unsigned rx = pending.rx & enabled.rx;
    UsbWorkspace *usb = controller.usb;
    UsbDevice *device = usb ? &usb->device : NULL;
    USB_IO |= ENABLE_IO;
    if (bus & BUS_RESET) {
        usb_bus_reset(device);
        usb_read_power();
        if (controller.flags & USB_HOST) {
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
        if (!controller.disconnect_pending || !(controller.flags & PEER_LINKED))
            controller.flags &= ~PEER_LINKED;
        usb_bus_reset(device);
        usb_suspend();
        controller.usb_idle = 1;
    }
    if ((tx & 1) && controller.usb)
        usb_control_irq(usb);
    complete(device, tx, controller.usb_tx_done);
    complete(device, rx, controller.usb_rx);
}
