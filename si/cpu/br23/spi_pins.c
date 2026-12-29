#include "cpu/br23/spi_pins.h"
#include "driver/br23.h"
#include "driver/gpio.h"
#include "kernel/fault.h"

const struct spi_platform_data *const spi_config[SPI_COUNT] = {
    [SPI_FLASH] = &spi0_p_data, [SPI_MAIN] = &spi1_p_data, [SPI_LEDS] = &spi2_p_data};

/* IO_MAP0 and IO_MAP1 */
enum { SPI0_GROUP = 3u << 16, SPI1_PORT_B = 1u << 4, SPI2_PORT_B = 1u << 16 };

static void flash_mux(uint8_t group)
{
    if (group == 'A')
        IO_MAP0 &= ~SPI0_GROUP;
}

static void main_mux(uint8_t group)
{
    switch (group) {
        case 'A':
            IO_MAP1 &= ~SPI1_PORT_B;
            break;
        case 'B':
            IO_MAP1 |= SPI1_PORT_B;
            break;
        default:
            break;
    }
}

static void led_mux(uint8_t group)
{
    switch (group) {
        case 'A':
            IO_MAP1 &= ~SPI2_PORT_B;
            break;
        case 'B':
            IO_MAP1 |= SPI2_PORT_B;
            break;
        default:
            break;
    }
}

void (*const spi_mux[SPI_COUNT])(uint8_t group) = {flash_mux, main_mux, led_mux};

/* Each cell is a BR23 pad number. The second SPI2 route uses D+ and D-.
 * Only the output pin of SPI2 is configured in the selected route. */
const SpiRoutes spi_routes[SPI_COUNT] = {
    [SPI_FLASH] = {1, {{PD(3), PD(2), PD(1), PD(0), PB(7), PD(5)}}},
    [SPI_MAIN] = {2,
                  {{SPI_NO_PIN, PB(2), PB(1), PB(0), SPI_NO_PIN, SPI_NO_PIN},
                   {SPI_NO_PIN, PC(3), PC(5), PC(4), SPI_NO_PIN, SPI_NO_PIN}}},
    [SPI_LEDS] = {2,
                  {{SPI_NO_PIN, SPI_NO_PIN, PB(10), SPI_NO_PIN, SPI_NO_PIN, SPI_NO_PIN},
                   {SPI_NO_PIN, PA(13), USB_DM, USB_DP, SPI_NO_PIN, SPI_NO_PIN}}}};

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

uint8_t spi_index(int device)
{
    if ((unsigned)device >= SPI_COUNT) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    return device;
}

uint8_t spi_group(int device)
{
    uint8_t index = spi_index(device);
    uint8_t group = spi_config[index]->port;
    if ((unsigned)(group - 'A') >= spi_routes[index].count) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    return group;
}

uint8_t spi_role(int device)
{
    /* A role query with no selected device returns the same code as SPI0. */
    if (device < 0)
        return SPI_NO_ROLE;
    return spi_config[spi_index(device)]->role;
}
