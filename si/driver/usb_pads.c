#include "driver/gpio.h"
#include "driver/br23.h"

/* The USB pair follows the P33 lines in the auxiliary GPIO bank. Each
 * function controls one pair of bits in the shared USB pad register. */
enum { DP = USB_DP - FIRST_RTC_PIN, INPUT = 2, PULLDOWN = 4, PULLUP = 6, DIGITAL = 9 };

#define USB_PAD(name, first_bit)                                                                   \
    void name(unsigned pad, bool on)                                                               \
    {                                                                                              \
        unsigned mask = 1u << (pad - DP + (first_bit));                                            \
        if (on)                                                                                    \
            USB_IO |= mask;                                                                        \
        else                                                                                       \
            USB_IO &= ~mask;                                                                       \
    }

USB_PAD(usb_pad_input, INPUT)
USB_PAD(usb_pad_pullup, PULLUP)
USB_PAD(usb_pad_pulldown, PULLDOWN)
USB_PAD(usb_pad_digital, DIGITAL)
