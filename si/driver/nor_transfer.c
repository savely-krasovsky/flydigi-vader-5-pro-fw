#include "driver/nor_spi.h"
#include "driver/br23.h"
#include "driver/spi_regs.h"

/* SPI0 runs from RAM while the flash controller is suspended. */
void nor_wait(void)
{
    __builtin_pi32v2_csync();
    while (!(SPI0->control & SPI_PENDING)) {
    }
    SPI0->control |= SPI_CLEAR;
}

void nor_send_byte(uint8_t value)
{
    SPI0->control |= SPI_BIDIRECTIONAL;
    SPI0->control &= ~SPI_READ;
    SPI0->data = value;
    nor_wait();
    SPI0->control &= ~SPI_BIDIRECTIONAL;
}

void nor_send_address(uint32_t offset)
{
    nor_send_byte(offset >> 16);
    nor_send_byte(offset >> 8);
    nor_send_byte(offset);
}

/* Direction and bus width are owned by the caller. */
uint8_t nor_read_lane(void)
{
    SPI0->data = 0xff;
    nor_wait();
    return SPI0->data;
}
