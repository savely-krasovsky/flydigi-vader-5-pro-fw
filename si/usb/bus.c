#include "usb/bus.h"
#include "driver/br23.h"
#include "driver/p33.h"
#include "reconstruction/ram.h"
#include "usb/controller.h"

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
    /* The controller gates each data endpoint separately. EP0 remains
     * available for setup packets while the interfaces reset. */
    USB_CONTROL |= USB_EP_DISABLE(1);
    USB_CONTROL |= USB_EP_DISABLE(2);
    USB_CONTROL |= USB_EP_DISABLE(3);
    USB_CONTROL |= USB_EP_DISABLE(4);

    if (controller.usb)
        for (unsigned i = 0; i < USB_INTERFACES; i++)
            if (controller.usb->reset[i])
                controller.usb->reset[i](device, UINT32_MAX);
}

void usb_resume_reset(void)
{
    p33_reset();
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
