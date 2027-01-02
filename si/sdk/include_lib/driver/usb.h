#ifndef SI_DRIVER_USB_H
#define SI_DRIVER_USB_H

#include "driver/cpu/br23/asm/usb.h"

/* MUSB_POWER */
enum { USB_ENABLE_SUSPEND = 1 };

void usb_phy_enable_io(void);
void usb_phy_wake(void);
void usb_suspend(void);
void usb_disable(void);

void usb_disable_data_endpoints(unsigned last);

#endif
