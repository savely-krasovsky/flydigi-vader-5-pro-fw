#ifndef SI_DRIVER_USB_H
#define SI_DRIVER_USB_H

#include "driver/cpu/br23/asm/usb.h"
#include <stdbool.h>
#include <stdint.h>

enum {
    USB_RX_READY = 1,
    USB_TX_READY = 2,
    USB_SENT_STALL = 4,
    USB_SETUP_END = 16,
    USB_CLEAR_SETUP = 128
};

enum { USB_TX_CLEAR_TOGGLE = 0x40, USB_RX_CLEAR_TOGGLE = 0x80 };

/* USB_INTRUSB and its mask. */
enum { USB_EVENT_SUSPEND = 1, USB_EVENT_RESUME = 2, USB_EVENT_RESET = 4 };

/* USB_POWER */
enum { USB_ENABLE_SUSPEND = 1 };

void usb_phy_start(void);
void usb_phy_stop(void);
void usb_phy_disconnect(void);
void usb_phy_enable_io(void);
void usb_phy_input(bool enable);
void usb_phy_resume(void);
void usb_suspend(void);
void usb_disable(void);

void usb_disable_data_endpoints(unsigned last);

#endif
