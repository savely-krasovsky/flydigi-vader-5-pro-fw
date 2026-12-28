#include "driver/gpio.h"
#include "driver/br23.h"
#include "driver/spi_pins.h"
#include "driver/usb_pad.h"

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

Gpio *const gpio_ports[] = {GPIO_A, GPIO_B, GPIO_C, GPIO_D};

/* Keep the active debug port and the external memory pins connected
 * while disabling unused input buffers. */
void gpio_start(void)
{
    unsigned route = UINT32_MAX;
    if (DEBUG_CONTROL & 1)
        route = (IO_MAP1 >> 21) & 3;

    GPIO_A->digital = PSRAM_CONTROL & 1 ? 0x1dc : 0;
    GPIO_A->digital_high = 0;
    /* The debug pair on PB1/PB2 gets an additional high-threshold
     * write before the two writes common to all routes. */
    if (route == 2) {
        GPIO_B->digital = 6;
        GPIO_B->digital_high = 2;
    } else {
        GPIO_B->digital = route == 3 ? 0xc0 : 0;
    }
    GPIO_B->digital_high = 2;
    GPIO_B->digital_high = 2;
    GPIO_C->digital = 0;
    GPIO_C->digital_high = 0;
    GPIO_D->digital = 0x36;
    GPIO_D->digital_high = 0;
    if (route != 1) {
        USB_CONTROL = 0;
        USB_PAD_SET(USB_DM, USB_PAD_DIGITAL, false);
        USB_PAD_SET(USB_DM, USB_PAD_DIGITAL_HIGH, false);
        USB_PAD_SET(USB_DP, USB_PAD_DIGITAL, false);
        USB_PAD_SET(USB_DP, USB_PAD_DIGITAL_HIGH, false);
    }
}
