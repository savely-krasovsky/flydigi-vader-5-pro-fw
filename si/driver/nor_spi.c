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
    SPI0->address = (uintptr_t)data;
    SPI0->count = length;
    nor_wait();
}

void nor_resume_continuous(void)
{
    /* Restore continuous read by issuing the opcode and clocking one byte. */
    uint32_t dummy;
    nor_read_data(&dummy, 0, 1, true);
}
