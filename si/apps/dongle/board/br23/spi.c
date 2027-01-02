#include "board_config.h"
#include "driver/cpu/br23/asm/spi.h"
#include <stdint.h>

/* The flash controller owns SPI0. It has no route for spi_open. */
const struct spi_platform_data spi0_p_data = {
    .port = UINT8_MAX, .mode = UINT8_MAX, .role = UINT8_MAX, .clk = UINT8_MAX};

const struct spi_platform_data spi1_p_data = {
    .port = TCFG_HW_SPI1_PORT,
    .mode = TCFG_HW_SPI1_MODE,
    .role = TCFG_HW_SPI1_ROLE,
    .clk = TCFG_HW_SPI1_BAUD,
};

/* Only the data output is wired to the LED strip. */
const struct spi_platform_data spi2_p_data = {
    .port = TCFG_HW_SPI2_PORT,
    .mode = TCFG_HW_SPI2_MODE,
    .role = TCFG_HW_SPI2_ROLE,
    .clk = TCFG_HW_SPI2_BAUD,
};
