#ifndef SI_USB_PAD_H
#define SI_USB_PAD_H

#include "driver/gpio.h"
#include "driver/usb.h"

/* Each D- bit follows its D+ counterpart in USB_IO_CON0. */
#define USB_PAD_SET(pin, dp_bit, on)                                                               \
    do {                                                                                           \
        unsigned mask = BIT((pin) - USB_DP + (dp_bit));                                            \
        if (on)                                                                                    \
            JL_USB_IO->CON0 |= mask;                                                               \
        else                                                                                       \
            JL_USB_IO->CON0 &= ~mask;                                                              \
    } while (0)

enum { USB_GPIO_MODE = BIT(IO_MODE) | BIT(IO_PU_MODE) };

#define USB_PAD_GPIO_MODE()                                                                        \
    do {                                                                                           \
        JL_USB_IO->CON0 |= USB_GPIO_MODE;                                                          \
        JL_USB->CON0 &= ~BIT(PHY_ON);                                                              \
    } while (0)

#endif
