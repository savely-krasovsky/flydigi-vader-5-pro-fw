#ifndef SI_BR23_SPI_PLATFORM_H
#define SI_BR23_SPI_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

/* The board and BR23 driver share these settings with the JieLi SDK. */
enum spi_role { SPI_ROLE_MASTER, SPI_ROLE_SLAVE };
enum spi_mode { SPI_MODE_BIDIR_1BIT };

struct spi_platform_data {
    uint8_t port, mode, role;
    uint32_t clk;
};

_Static_assert(sizeof(struct spi_platform_data) == 8 &&
                   offsetof(struct spi_platform_data, mode) == 1 &&
                   offsetof(struct spi_platform_data, role) == 2 &&
                   offsetof(struct spi_platform_data, clk) == 4,
               "BR23 SPI platform data");

extern const struct spi_platform_data spi0_p_data, spi1_p_data, spi2_p_data;

#endif
