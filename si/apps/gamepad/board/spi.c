#include "include_lib/driver/cpu/br23/asm/spi.h"
#include <stdint.h>

/* The flash controller owns SPI0. It has no route for spi_open. */
const struct spi_platform_data spi0_p_data = {
    .port = UINT8_MAX, .mode = UINT8_MAX, .role = UINT8_MAX, .clk = UINT8_MAX};

const struct spi_platform_data spi1_p_data = {
    .port = 'B', .mode = SPI_MODE_BIDIR_1BIT, .role = SPI_ROLE_SLAVE, .clk = 6000000};

/* Only the data output is wired to the LED strip. */
const struct spi_platform_data spi2_p_data = {
    .port = 'A', .mode = SPI_MODE_BIDIR_1BIT, .role = SPI_ROLE_MASTER, .clk = 8000000};
