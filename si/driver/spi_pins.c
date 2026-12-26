#include "driver/spi_pins.h"
#include "driver/br23.h"
#include "driver/gpio.h"

enum { SPI0_GROUP = 3u << 16, SPI1_PORT_B = 1u << 4, SPI2_PORT_B = 1u << 16 };

static void flash_mux(int device)
{
    if (spi_group(device) == 'A')
        IO_MAP0 &= ~SPI0_GROUP;
}

static void main_mux(int device)
{
    switch (spi_group(device)) {
        case 'A':
            IO_MAP1 &= ~SPI1_PORT_B;
            break;
        case 'B':
            IO_MAP1 |= SPI1_PORT_B;
            break;
    }
}

static void led_mux(int device)
{
    switch (spi_group(device)) {
        case 'A':
            IO_MAP1 &= ~SPI2_PORT_B;
            break;
        case 'B':
            IO_MAP1 |= SPI2_PORT_B;
            break;
    }
}

static void (*const spi_mux[SPI_COUNT])(int) = {flash_mux, main_mux, led_mux};

typedef enum { PIN_OUTPUT, PIN_INPUT } PinDirection;

static void spi_pin(uint8_t pin, PinDirection direction)
{
    if (pin == SPI_NO_PIN)
        return;
    gpio_direction(pin, direction == PIN_INPUT);
    gpio_digital(pin, true);
    gpio_pullup(pin, false);
    gpio_pulldown(pin, false);
}

void spi_configure_pins(int device)
{
    unsigned index = spi_index(device);
    spi_mux[index](device);
    unsigned route = spi_group(device) - 'A';
    uint8_t role = spi_role(device);
    bool duplex = index == SPI_MAIN || index == SPI_LEDS;
    if (duplex)
        spi_full_duplex(device);
    const SpiPins *pins = &spi_routes[index].group[route];
    if (index == SPI_LEDS && route == 1) {
        /* SPI2 group B routes clock and output through the USB pads. */
        enum {
            GPIO_MODE = 1 << 11,
            DP_INPUT = 1 << 2,
            DM_INPUT = 1 << 3,
            DP_DIGITAL = 1 << 9,
            DM_DIGITAL = 1 << 10
        };
        USB_IO |= GPIO_MODE;
        spi_pin(pins->input, PIN_INPUT);
        USB_IO &= ~DP_INPUT;
        USB_IO &= ~DM_INPUT;
        USB_IO |= DP_DIGITAL;
        USB_IO |= DM_DIGITAL;
        return;
    }
    spi_pin(pins->clock, role == SPI_MASTER_ROLE ? PIN_OUTPUT : PIN_INPUT);
    spi_pin(pins->output, PIN_OUTPUT);
    if (duplex)
        spi_pin(pins->input, PIN_INPUT);
}
