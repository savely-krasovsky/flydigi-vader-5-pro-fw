#include "driver/spi_pins.h"
#include "driver/br23.h"
#include "driver/gpio.h"
#include "driver/spi.h"
#include "system/fault.h"

enum { NO_PIN = 255, SPI0_GROUP = 3u << 16, SPI1_PORT_B = 1u << 4, SPI2_PORT_B = 1u << 16 };

typedef struct {
    uint8_t select, input, output, clock, data2, data3;
} SpiPins;

typedef struct {
    unsigned count;
    SpiPins group[2];
} SpiRoutes;

_Static_assert(sizeof(SpiPins) == 6 && offsetof(SpiPins, clock) == 3, "SPI signals");
_Static_assert(sizeof(SpiRoutes) == 16 && offsetof(SpiRoutes, group) == 4, "SPI routes");

/* Each cell is a BR23 pad number. The second SPI2 route uses D+ and D-.
 * Only the output pin of SPI2 is configured in the selected route. */
static const SpiRoutes spi_routes[SPI_COUNT] = {
    [SPI_FLASH] = {1, {{PD(3), PD(2), PD(1), PD(0), PB(7), PD(5)}}},
    [SPI_MAIN] = {2,
                  {{NO_PIN, PB(2), PB(1), PB(0), NO_PIN, NO_PIN},
                   {NO_PIN, PC(3), PC(5), PC(4), NO_PIN, NO_PIN}}},
    [SPI_LEDS] = {2,
                  {{NO_PIN, NO_PIN, PB(10), NO_PIN, NO_PIN, NO_PIN},
                   {NO_PIN, PA(13), USB_DM, USB_DP, NO_PIN, NO_PIN}}}};

static uint8_t spi_group(int device)
{
    uint8_t index = spi_index(device);
    uint8_t group = index == SPI_MAIN ? 'B' : index == SPI_LEDS ? 'A' : NO_PIN;
    if ((unsigned)(group - 'A') >= spi_routes[index].count) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    return group;
}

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

static void spi_pin(uint8_t pin, bool input)
{
    if (pin == NO_PIN)
        return;
    gpio_direction(pin, input);
    gpio_digital(pin, true);
    gpio_pullup(pin, false);
    gpio_pulldown(pin, false);
}

void spi_configure_pins(int device, bool slave)
{
    unsigned index = spi_index(device);
    spi_mux[index](device);
    spi_full_duplex(device);
    const SpiPins *pins = &spi_routes[index].group[spi_group(device) - 'A'];
    spi_pin(pins->clock, slave);
    spi_pin(pins->output, false);
    spi_pin(pins->input, true);
}
