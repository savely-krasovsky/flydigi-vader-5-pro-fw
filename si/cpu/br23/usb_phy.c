#include "driver/usb.h"
#include "driver/br23.h"

enum {
    USB_CONNECT = 1u << 11,
    USB_IO_ENABLE = 1u << 12,
    INPUT_PINS = 3u << 2,
    USB_GPIO = 1u << 11,
    DP_PULLUP = 1u << 6,
    DM_PULLDOWN = 1u << 5,
    PULLDOWNS = 3u << 4,
    PULLUPS = 3u << 6,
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
    USB_CONTROL |= USB_PHY_ON;
    USB_IO &= ~PULLDOWNS;
    USB_IO &= ~PULLUPS;
    USB_IO |= DP_PULLUP;
    USB_CONTROL |= USB_DEVICE_ENABLE;
    usb_write_power(USB_HIGH_SPEED_ENABLE);
    usb_enable_events(0);
    usb_disable_tx(-1);
    usb_disable_rx(-1);
    USB_CONTROL |= USB_CONNECT;
}

void usb_phy_stop(void)
{
    USB_IO &= ~DM_PULLDOWN;
    USB_IO &= ~PULLUPS;
    /* The meaning of bit 9 is unknown. */
    USB_CONTROL |= USB_PHY_ON | (1u << 9);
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
        USB_IO |= USB_PIN_MODE | INPUT_PINS;
    } else
        USB_IO &= ~USB_PIN_MODE;
}

void usb_phy_resume(void)
{
    USB_CONTROL |= USB_PHY_ON;
    usb_phy_input(false);
}

void usb_suspend(void)
{
    enum { DP_PULLDOWN = 1u << 4, DP_INPUT = 1u << 2 };
    USB_IO |= DP_PULLUP;
    USB_IO &= ~DP_PULLDOWN;
    USB_IO |= USB_PIN_MODE;
    USB_CONTROL &= ~USB_PHY_ON;
    USB_IO |= DP_INPUT;
    USB_IO |= USB_PIN_MODE;
    USB_CONTROL &= ~USB_PHY_ON;
    usb_read(USB_INTRUSB);
}

void usb_disable(void)
{
    USB_CONTROL = 0;
    USB_CONTROL1 = 0;
    USB_IO = 0;
    USB_IO1 = 0;
}
