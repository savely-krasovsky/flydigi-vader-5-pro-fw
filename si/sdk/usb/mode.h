#ifndef SI_USB_MODE_H
#define SI_USB_MODE_H

#include <stdint.h>

/* The application chooses the interfaces and their descriptor order. */
void usb_select_classes(uint8_t port, unsigned classes);
void usb_mode(uint8_t port, unsigned classes);

#endif
