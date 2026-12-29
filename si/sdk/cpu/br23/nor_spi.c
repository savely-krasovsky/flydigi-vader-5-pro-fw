#include "cpu/br23/nor_spi.h"
#include "driver/flash.h"
#include "cpu/br23/nor_bus.h"
#include "cpu/br23/nor_transfer.h"
#include "cpu/br23/sfc.h"
#include "driver/spi_regs.h"

#pragma code_seg(".ram_code.nor")

/* Opcodes of the flash chip. */
enum { PAGE_PROGRAM = 0x02, READ_STATUS = 0x05, WRITE_ENABLE = 0x06, EXIT_CONTINUOUS = 0xff };

/* The status register of the flash chip. */
enum { STATUS_BUSY = 1u << 0 };

/* The driver waits up to 50 seconds for an erase or a write. */
enum { READY_POLL_US = 100, READY_POLLS = 500000 };

/* Tests name this hook. The transfers already run from internal RAM, so there
 * is nothing to load into the cache. */
void nor_cache_prime(void) {}

/* The chip select needs no delay at this bus rate. */
void nor_select_delay(volatile uint32_t ticks)
{
    (void)&ticks;
}

bool nor_exit_continuous(void)
{
    unsigned mode = sfc_read_mode();
    switch (mode) {
        case NOR_QUAD_CONTINUOUS:
            nor_select(false);
            break;
        case NOR_DUAL_CONTINUOUS:
            nor_select(false);
            nor_send_byte(EXIT_CONTINUOUS);
            break;
        default:
            return false;
    }
    nor_send_byte(EXIT_CONTINUOUS);
    nor_select(true);
    return true;
}

void nor_write_enable(void)
{
    nor_select(false);
    nor_send_byte(WRITE_ENABLE);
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
    nor_send_byte(READ_STATUS);
    uint8_t status = nor_receive_byte();
    nor_select(true);
    return status & STATUS_BUSY;
}

void nor_wait_ready(void)
{
    unsigned attempts = READY_POLLS;
    do {
        if (!nor_status_busy())
            return;
        nor_delay(READY_POLL_US);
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
    nor_send_byte(PAGE_PROGRAM);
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
