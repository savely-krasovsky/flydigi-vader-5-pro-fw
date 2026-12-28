#include "driver/gpio.h"
#include "driver/usb_pad.h"
#include "driver/spi_pins.h"

#define USB_PAD(name, field)                                                                       \
    void name(unsigned pad, bool on)                                                               \
    {                                                                                              \
        USB_PAD_SET(pad + FIRST_RTC_PIN, field, on);                                               \
    }

USB_PAD(usb_pad_input, USB_PAD_INPUT)

static Gpio *gpio_port(unsigned pin)
{
    return pin <= FIRST_RTC_PIN ? gpio_ports[pin >> 4] : NULL;
}

void gpio_input(unsigned pin)
{
    if (pin >= FIRST_RTC_PIN) {
        if (pin >= USB_DP) {
            USB_PAD_GPIO_MODE();
            usb_pad_input(pin - FIRST_RTC_PIN, true);
        }
        return;
    }

    Gpio *port = gpio_port(pin);
    if (port)
        port->direction |= 1u << (pin & 15);
}

USB_PAD(usb_pad_pullup, USB_PAD_PULLUP)

void gpio_pullup(unsigned pin, bool on)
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

USB_PAD(usb_pad_pulldown, USB_PAD_PULLDOWN)

void gpio_pulldown(unsigned pin, bool on)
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

USB_PAD(usb_pad_digital, USB_PAD_DIGITAL)

void gpio_digital(unsigned pin, bool on)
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

/* The SPI pin helper uses this bidirectional variant of gpio_input. */
void gpio_direction(unsigned pin, bool input)
{
    if (pin >= FIRST_RTC_PIN) {
        if (pin < USB_DP)
            return;
        USB_PAD_GPIO_MODE();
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
