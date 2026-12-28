#include "driver/nor_spi.h"
#include "driver/br23.h"
#include "driver/flash.h"
#include "driver/nor_bus.h"
#include "driver/nor_transfer.h"
#include "driver/spi_regs.h"

#pragma code_seg(".ram_code.nor")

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

void nor_write_enable(void)
{
    nor_select(false);
    nor_send_byte(0x06);
    nor_select(true);
}

void nor_dma(const void *data, unsigned length)
{
    /* SPI0 reads the caller's buffer directly. Complete the page transfer
     * before the caller releases chip select and advances the source. */
    SPI0->address = (uintptr_t)data;
    SPI0->count = length;
    nor_wait();
}

bool nor_status_busy(void)
{
    nor_select(false);
    nor_send_byte(0x05);
    uint8_t status = nor_receive_byte();
    nor_select(true);
    return status & 1;
}

/* Programming and erase use the same status polling sequence while the
 * serial flash controller cannot fetch instructions. */
void nor_wait_ready(void)
{
    unsigned attempts = 500000;
    do {
        if (!nor_status_busy())
            return;
        nor_delay(100);
    } while (--attempts);
}

void nor_resume_continuous(void)
{
    /* Restore continuous read by issuing the opcode and clocking one byte. */
    uint32_t dummy;
    nor_read_data(&dummy, 0, 1, true);
}

int nor_program(const void *data, uint32_t offset, unsigned length, int dma)
{
    if (!length)
        return 0;
    nor_enter();
    bool resume = nor_exit_continuous();
    nor_write_enable();
    nor_select(false);
    nor_send_byte(0x02);
    nor_send_address(offset);
    if (dma) {
        nor_dma(data, length);
    } else {
        const uint8_t *bytes = data;
        for (unsigned i = 0; i < length; i++)
            nor_send_byte(bytes[i]);
    }
    nor_select(true);
    flash_cache_drop(flash_address(offset), length);
    nor_wait_ready();
    if (resume)
        nor_resume_continuous();
    nor_leave(0);
    return 0;
}
