#include "usb/device.h"
#include "driver/br23.h"
#include "reconstruction/ram.h"
#include "usb/controller.h"
#include "system/interrupt.h"

/* Both registration paths accept index five. Preserve the original word
 * write at that boundary, even though dispatch only visits slots 0..4. */
unsigned usb_register_setup(unsigned interface, UsbHandler handler)
{
    if (interface > USB_INTERFACES)
        return 0;
    UsbWorkspace *usb = controller.usb;
    if (usb) {
        uintptr_t slot = (uintptr_t)usb->handlers + interface * sizeof(handler);
        *(UsbHandler *)slot = handler;
    }
    return interface;
}

unsigned usb_register_reset(unsigned interface, UsbReset handler)
{
    if (interface > USB_INTERFACES)
        return 0;
    UsbWorkspace *usb = controller.usb;
    if (usb) {
        uintptr_t slot = (uintptr_t)usb->reset + interface * sizeof(handler);
        *(UsbReset *)slot = handler;
    }
    return interface;
}

void usb_disable(void)
{
    USB_CONTROL = 0;
    USB_CONTROL1 = 0;
    USB_IO = 0;
    USB_IO1 = 0;
}

void usb_set_address(unsigned address)
{
    critical_enter();
    usb_select(0);
    usb_write(USB_FADDR, address);
    interrupt_unlock();
}

void usb_bus_reset(UsbDevice *device)
{
    controller.usb->device.state = USB_DEFAULT;
    usb_set_address(0);
    for (unsigned i = 1; i <= 4; i++)
        USB_CONTROL |= 1u << (19 + i);

    if (controller.usb)
        for (unsigned i = 0; i < USB_INTERFACES; i++)
            if (controller.usb->reset[i])
                controller.usb->reset[i](device, UINT32_MAX);
}

void usb_resume(void)
{
    USB_CONTROL |= USB_PHY_ON;
    USB_IO &= ~USB_PIN_MODE;
    usb_set_address(controller.usb->device.address);
    controller.usb->device.state = USB_ADDRESSED;
}

void usb_suspend(void)
{
    enum { DP_PULLUP = 1u << 6, DP_PULLDOWN = 1u << 4, DP_INPUT = 1u << 2 };
    USB_IO |= DP_PULLUP;
    USB_IO &= ~DP_PULLDOWN;
    USB_IO |= USB_PIN_MODE;
    USB_CONTROL &= ~USB_PHY_ON;
    USB_IO |= DP_INPUT;
    USB_IO |= USB_PIN_MODE;
    USB_CONTROL &= ~USB_PHY_ON;
    usb_read(USB_INTRUSB);
}
