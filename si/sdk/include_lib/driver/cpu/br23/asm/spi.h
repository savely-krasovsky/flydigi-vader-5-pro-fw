#ifndef SI_BR23_SPI_PLATFORM_H
#define SI_BR23_SPI_PLATFORM_H

#include <stdint.h>

/* The board and BR23 driver share these settings with the JieLi SDK. */
enum spi_role { SPI_ROLE_MASTER, SPI_ROLE_SLAVE };
enum spi_mode { SPI_MODE_BIDIR_1BIT };
typedef const int spi_dev;

struct spi_platform_data {
    uint8_t port, mode, role;
    uint32_t clk;
};

_Static_assert(sizeof(struct spi_platform_data) == 8, "BR23 SPI platform data");

extern const struct spi_platform_data spi0_p_data, spi1_p_data, spi2_p_data;
int spi_open(spi_dev spi);
int spi_set_baud(spi_dev device, uint32_t hz);
int spi_send_byte(spi_dev spi, uint8_t byte);
void spi_dma_set_addr_for_isr(spi_dev device, void *buffer, uint32_t count, uint8_t direction);
void spi_set_ie(spi_dev device, uint8_t enabled);
uint8_t spi_get_pending(spi_dev device);
void spi_clear_pending(spi_dev device);

#endif
