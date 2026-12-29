#ifndef SI_USB_PAD_H
#define SI_USB_PAD_H

#include "driver/gpio.h"

/* The USB pair follows the P33 lines in the auxiliary GPIO bank.
 * Each field spans adjacent D+ and D- bits in the USB pad register. */
enum {
    USB_PAD_INPUT = 2,
    USB_PAD_PULLDOWN = 4,
    USB_PAD_PULLUP = 6,
    USB_PAD_DIGITAL = 9,
    USB_PAD_DIGITAL_HIGH = 13
};

#define USB_PAD_SET(pin, field, on)                                                                \
    do {                                                                                           \
        unsigned mask = 1u << ((pin) - USB_DP + (field));                                          \
        if (on)                                                                                    \
            USB_IO |= mask;                                                                        \
        else                                                                                       \
            USB_IO &= ~mask;                                                                       \
    } while (0)

enum { USB_GPIO_MODE = (1u << 11) | (1u << 8), USB_ENABLE = 1u };

#define USB_PAD_GPIO_MODE()                                                                        \
    do {                                                                                           \
        USB_IO |= USB_GPIO_MODE;                                                                   \
        USB_CONTROL &= ~USB_ENABLE;                                                                \
    } while (0)

#endif
