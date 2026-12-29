#ifndef SI_USB_CONFIG_H
#define SI_USB_CONFIG_H

#include <stdint.h>

/* The platform supplies per-port storage, the stack owns the live pointers. */
unsigned usb_config(uint8_t port);
unsigned usb_release(uint8_t port);

void usb_clear_handlers(uint8_t port);
void usb_var_init(uint8_t port, void *storage);
void usb_setup_init(uint8_t port, void *storage);

#endif
