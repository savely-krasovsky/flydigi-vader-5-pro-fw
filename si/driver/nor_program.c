#pragma code_seg(".ram_code.nor")

#include "driver/nor.h"
#include "driver/flash.h"
#include "driver/flash_cache.h"
#include "driver/nor_bus.h"
#include "driver/nor_spi.h"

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
