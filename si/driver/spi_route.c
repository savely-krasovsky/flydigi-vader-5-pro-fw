#include "driver/spi_pins.h"
#include "reconstruction/catalog.h"
#include "system/fault.h"

#pragma code_seg(".spi_code")

uint8_t spi_index(int device)
{
    if (device >= SPI_COUNT) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    return device;
}

uint8_t spi_group(int device)
{
    uint8_t index = spi_index(device);
    uint8_t group = index == SPI_MAIN ? 'B' : index == SPI_LEDS ? 'A' : UINT8_MAX;
    if ((unsigned)(group - 'A') >= catalog.spi_routes[index].count) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    return group;
}

uint8_t spi_role(int device)
{
    uint8_t index = spi_index(device);
    return index == SPI_MAIN ? SPI_SLAVE_ROLE : index == SPI_LEDS ? SPI_MASTER_ROLE : SPI_NO_ROLE;
}
