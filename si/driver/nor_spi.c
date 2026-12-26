#include "driver/nor_spi.h"
#include "driver/br23.h"
#include "driver/spi_regs.h"

void nor_select(bool high)
{
    enum { SELECT = 1u << 3 };
    GPIO_D->direction &= ~SELECT;
    uint32_t pins = GPIO_D->output;
    GPIO_D->output = high ? pins | SELECT : pins & ~SELECT;
}

bool nor_exit_continuous(void)
{
    unsigned mode = (SFC->control >> 8) & 15;
    switch (mode) {
        case NOR_QUAD_CONTINUOUS:
            nor_select(false);
            break;
        case NOR_DUAL_CONTINUOUS:
            nor_select(false);
            nor_send_byte(0xff);
            break;
        default:
            return false;
    }
    nor_send_byte(0xff);
    nor_select(true);
    return true;
}

void nor_dma(const void *data, unsigned length)
{
    /* SPI0 reads the caller's buffer directly. Complete the page transfer
     * before the caller releases chip select and advances the source. */
    SPI0->address = (uintptr_t)data;
    SPI0->count = length;
    nor_wait();
}

void nor_write_enable(void)
{
    nor_select(false);
    nor_send_byte(0x06);
    nor_select(true);
}
