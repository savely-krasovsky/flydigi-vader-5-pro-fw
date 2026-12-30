#include "driver/usb.h"
#include "cpu/br23/usb_pad.h"

void usb_phy_enable_io(void)
{
    JL_USB_IO->CON0 |= BIT(SR);
}

void usb_phy_wake(void)
{
    JL_USB->CON0 |= BIT(PHY_ON);
    JL_USB_IO->CON0 &= ~USB_GPIO_MODE;
}

void usb_suspend(void)
{
    JL_USB_IO->CON0 |= BIT(DPPU);
    JL_USB_IO->CON0 &= ~BIT(DPPD);
    USB_PAD_GPIO_MODE();
    JL_USB_IO->CON0 |= BIT(DPIE);
    USB_PAD_GPIO_MODE();
    musb_read_usb(0, MUSB_INTRUSB);
}

void usb_disable(void)
{
    JL_USB->CON0 = 0;
    JL_USB->CON1 = 0;
    JL_USB_IO->CON0 = 0;
    JL_USB_IO->CON1 = 0;
}
