#include "driver/usb.h"
#include "cpu/br23/usb_pad.h"
#include "driver/br23.h"

enum {
    USB_INTRUSB = 6,
    USB_CONNECT = 1u << 11,
    USB_IO_ENABLE = 1u << 12,
    INPUT_PINS = 3u << USB_PAD_INPUT,
    USB_GPIO = 1u << 11,
    PULLDOWNS = 3u << USB_PAD_PULLDOWN,
    PULLUPS = 3u << USB_PAD_PULLUP,
    USB_DEVICE_ENABLE = 0x3c,
    USB_HIGH_SPEED_ENABLE = 1u << 6
};

void usb_phy_start(void)
{
    USB_IO &= ~USB_GPIO;
    usb_phy_enable_io();
    /* The meaning of these bits is unknown. */
    USB_CONTROL &= ~0x4034u;
    USB_CONTROL1 = 0;
    USB_CONTROL |= USB_ENABLE;
    USB_IO &= ~PULLDOWNS;
    USB_IO &= ~PULLUPS;
    USB_PAD_SET(USB_DP, USB_PAD_PULLUP, true);
    USB_CONTROL |= USB_DEVICE_ENABLE;
    usb_write_power(0, USB_HIGH_SPEED_ENABLE);
    usb_write_intr_usbe(0, 0);
    usb_clr_intr_txe(0, -1);
    usb_clr_intr_rxe(0, -1);
    USB_CONTROL |= USB_CONNECT;
}

void usb_phy_stop(void)
{
    USB_PAD_SET(USB_DM, USB_PAD_PULLDOWN, false);
    USB_IO &= ~PULLUPS;
    /* The meaning of bit 9 is unknown. */
    USB_CONTROL |= USB_ENABLE | (1u << 9);
    usb_phy_disconnect();
}

void usb_phy_disconnect(void)
{
    USB_CONTROL &= ~USB_CONNECT;
}

void usb_phy_enable_io(void)
{
    USB_IO |= USB_IO_ENABLE;
}

void usb_phy_input(bool enable)
{
    if (enable) {
        /* The meaning of these bits is unknown. */
        while (USB_CONTROL & 0x30000) {
        }
        USB_IO |= USB_GPIO_MODE | INPUT_PINS;
    } else
        USB_IO &= ~USB_GPIO_MODE;
}

void usb_phy_resume(void)
{
    USB_CONTROL |= USB_ENABLE;
    usb_phy_input(false);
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
