#ifndef SI_GPIO_H
#define SI_GPIO_H

#include <stdbool.h>

/* The RTC pins between PD7 and USB D+ use P33 instead. */
enum { PC2 = 34, FIRST_RTC_PIN = 56, USB_DP = 61, USB_DM };

void gpio_input(unsigned pin);
void gpio_pullup(unsigned pin, bool on);
void gpio_pulldown(unsigned pin, bool on);
void gpio_digital(unsigned pin, bool on);

#endif
