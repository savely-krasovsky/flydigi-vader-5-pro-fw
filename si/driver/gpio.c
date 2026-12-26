#include "driver/gpio.h"
#include "driver/br23.h"
#include "driver/spi_pins.h"

enum { USB_GPIO_MODE = (1u << 11) | (1u << 8), USB_ENABLE = 1u };

/* BR23 gpio.c.o places the GPIO helpers in .gpio_ram (in flash when
 * LED7 is disabled) and specializes calls with constant arguments. */
#pragma code_seg(".gpio_ram")
#define GPIO_API __attribute__((always_inline_when_const_args))

/* The USB pair follows the P33 lines in the auxiliary GPIO bank. Each
 * function controls one pair of bits in the shared USB pad register. */
enum { DP = USB_DP - FIRST_RTC_PIN, INPUT = 2, PULLDOWN = 4, PULLUP = 6, DIGITAL = 9 };

#define USB_PAD(name, first_bit)                                                                   \
    GPIO_API void name(unsigned pad, bool on)                                                      \
    {                                                                                              \
        unsigned mask = 1u << (pad - DP + (first_bit));                                            \
        if (on)                                                                                    \
            USB_IO |= mask;                                                                        \
        else                                                                                       \
            USB_IO &= ~mask;                                                                       \
    }

USB_PAD(usb_pad_input, INPUT)

static Gpio *gpio_port(unsigned pin)
{
    return pin <= FIRST_RTC_PIN ? gpio_ports[pin >> 4] : NULL;
}

GPIO_API void gpio_input(unsigned pin)
{
    if (pin >= FIRST_RTC_PIN) {
        if (pin >= USB_DP) {
            USB_IO |= USB_GPIO_MODE;
            USB_CONTROL &= ~USB_ENABLE;
            usb_pad_input(pin - FIRST_RTC_PIN, true);
        }
        return;
    }

    Gpio *port = gpio_port(pin);
    if (port)
        port->direction |= 1u << (pin & 15);
}

USB_PAD(usb_pad_pullup, PULLUP)

GPIO_API void gpio_pullup(unsigned pin, bool on)
{
    if (pin >= FIRST_RTC_PIN) {
        if (pin >= USB_DP) {
            usb_pad_pullup(pin - FIRST_RTC_PIN, on);
        }
        return;
    }

    Gpio *port = gpio_port(pin);
    if (!port)
        return;
    if (on)
        port->pullup |= 1u << (pin & 15);
    else
        port->pullup &= ~(1u << (pin & 15));
}

USB_PAD(usb_pad_pulldown, PULLDOWN)

GPIO_API void gpio_pulldown(unsigned pin, bool on)
{
    if (pin >= FIRST_RTC_PIN) {
        if (pin >= USB_DP) {
            usb_pad_pulldown(pin - FIRST_RTC_PIN, on);
        }
        return;
    }

    Gpio *port = gpio_port(pin);
    if (!port)
        return;
    if (on)
        port->pulldown |= 1u << (pin & 15);
    else
        port->pulldown &= ~(1u << (pin & 15));
}

USB_PAD(usb_pad_digital, DIGITAL)

GPIO_API void gpio_digital(unsigned pin, bool on)
{
    if (pin >= FIRST_RTC_PIN) {
        if (pin >= USB_DP) {
            usb_pad_digital(pin - FIRST_RTC_PIN, on);
        }
        return;
    }

    Gpio *port = gpio_port(pin);
    if (!port)
        return;
    if (on)
        port->digital |= 1u << (pin & 15);
    else
        port->digital &= ~(1u << (pin & 15));
}

/* BR23 puts SPI setup code between _SPI_CODE_START and _SPI_CODE_END.
 * The SPI pin helper uses this bidirectional variant of gpio_input. */
#pragma code_seg(".spi_code")

GPIO_API void gpio_direction(unsigned pin, bool input)
{
    if (pin >= FIRST_RTC_PIN) {
        if (pin < USB_DP)
            return;
        USB_IO |= USB_GPIO_MODE;
        USB_CONTROL &= ~USB_ENABLE;
        usb_pad_input(pin - FIRST_RTC_PIN, input);
        return;
    }

    Gpio *port = gpio_port(pin);
    if (!port)
        return;
    if (input)
        port->direction |= 1u << (pin & 15);
    else
        port->direction &= ~(1u << (pin & 15));
}

void spi_pin(uint8_t pin, PinDirection direction)
{
    if (pin == SPI_NO_PIN)
        return;
    if (direction == PIN_INPUT)
        gpio_direction(pin, true);
    else
        gpio_direction(pin, false);
    gpio_digital(pin, true);
    gpio_pullup(pin, false);
    gpio_pulldown(pin, false);
}
