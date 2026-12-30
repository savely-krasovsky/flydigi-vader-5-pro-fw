#include "driver/usb.h"
#include "cpu/br23/usb_pad.h"
#include "driver/br23.h"

enum { USB_INTRUSB = 6, USB_IO_ENABLE = 1u << 12 };

void usb_phy_enable_io(void)
{
    USB_IO |= USB_IO_ENABLE;
}

void usb_phy_wake(void)
{
    USB_CONTROL |= USB_ENABLE;
    USB_IO &= ~USB_GPIO_MODE;
}

void usb_suspend(void)
{
    USB_PAD_SET(USB_DP, USB_PAD_PULLUP, true);
    USB_PAD_SET(USB_DP, USB_PAD_PULLDOWN, false);
    USB_PAD_GPIO_MODE();
    USB_PAD_SET(USB_DP, USB_PAD_INPUT, true);
    USB_PAD_GPIO_MODE();
    musb_read_usb(0, USB_INTRUSB);
}

void usb_disable(void)
{
    USB_CONTROL = 0;
    USB_CONTROL1 = 0;
    USB_IO = 0;
    USB_IO1 = 0;
}
