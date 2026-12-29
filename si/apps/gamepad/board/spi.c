#include "driver/spi.h"

const SpiConfig spi_config[SPI_COUNT] = {
    /* The flash controller owns SPI0. There is no board route for spi_open. */
    [SPI_FLASH] = {.group = UINT8_MAX, .mode = SPI_NO_MODE, .role = SPI_NO_ROLE, .hz = UINT8_MAX},
    [SPI_MAIN] = {.group = 'B', .mode = SPI_FULL_DUPLEX, .role = SPI_SLAVE_ROLE, .hz = 6000000},
    /* The LED strip uses only the data output, even in full duplex mode. */
    [SPI_LEDS] = {.group = 'A', .mode = SPI_FULL_DUPLEX, .role = SPI_MASTER_ROLE, .hz = 8000000},
};
