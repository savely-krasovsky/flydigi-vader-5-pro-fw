#ifndef SI_GPIO_H
#define SI_GPIO_H

#include "driver/br23.h"
#include <stdbool.h>

extern Gpio *const gpio_ports[4];

#define PA(pin) (pin)
#define PB(pin) (16 + (pin))
#define PC(pin) (32 + (pin))
#define PD(pin) (48 + (pin))

/* The RTC pins between PD7 and USB D+ use P33 instead. */
enum { FIRST_RTC_PIN = 56, USB_DP = 61, USB_DM };

void usb_pad_input(unsigned pad, bool input);
void usb_pad_pullup(unsigned pad, bool on);
void usb_pad_pulldown(unsigned pad, bool on);
void usb_pad_digital(unsigned pad, bool on);

void gpio_start(void);
void gpio_direction(unsigned pin, bool input);
void gpio_input(unsigned pin);
void gpio_pullup(unsigned pin, bool on);
void gpio_pulldown(unsigned pin, bool on);
void gpio_digital(unsigned pin, bool on);

#endif
