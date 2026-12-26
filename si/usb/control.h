#ifndef SI_USB_CONTROL_H
#define SI_USB_CONTROL_H

#include <stdint.h>

uint8_t usb_control_status(void);
void usb_control_write(unsigned command);
void usb_ack_status(void);
void usb_ack_data(void);
void usb_stall(void);
void usb_send_status(void);

#endif
