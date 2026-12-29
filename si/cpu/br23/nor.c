#include "driver/nor.h"
#include "driver/flash.h"
#include "cpu/br23/flash_state.h"
#include "cpu/br23/nor_bus.h"
#include "cpu/br23/nor_spi.h"
#include "cpu/br23/nor_transfer.h"

#pragma code_seg(".ram_code.nor")

/* Opcodes of the flash chip. */
enum {
    READ_JEDEC_ID = 0x9f,
    POWER_DOWN = 0xb9,
    RELEASE_POWER_DOWN = 0xab,
    RESUME_ERASE = 0x7a,
    SUSPEND_ERASE = 0x75,
    ERASE_4K = 0x20,
    ERASE_64K = 0xd8,
    ERASE_256 = 0x81
};

unsigned nor_read(void *data, uint32_t offset, unsigned length)
{
    nor_enter();
    nor_read_data(data, offset, length, false);
    nor_leave(0);
    return length;
}

void nor_invalidate(uint32_t offset, unsigned length)
{
    nor_enter();
    /* The core has to see this before the scan of the cache tags. */
    __asm__ volatile("trigger" ::: "memory");
    flash_cache_drop(flash_address(offset), length);
    nor_leave(0);
}

/* Power transitions detach mapped reads. Suspend and resume are
 * issued inside an existing transaction. */
void nor_sleep(void)
{
    nor_enter();
    bool resume = nor_exit_continuous();
    nor_select(false);
    nor_send_byte(POWER_DOWN);
    nor_select(true);
    if (resume)
        nor_resume_continuous();
    nor_leave(0);
}

int nor_erase(unsigned command, uint32_t offset)
{
    unsigned size;
    uint8_t opcode;
    switch (command) {
        case ERASE_SECTOR:
            opcode = ERASE_4K;
            size = FLASH_SECTOR_BYTES;
            break;
        case ERASE_BLOCK:
            opcode = ERASE_64K;
            size = FLASH_BLOCK_BYTES;
            break;
        case ERASE_PAGE:
            opcode = ERASE_256;
            size = FLASH_PAGE_BYTES;
            break;
        default:
            return -1;
    }

    offset &= -size;
    if (offset == (spi_flash.state.limit & -size))
        return -1;
    nor_enter();
    bool resume = nor_exit_continuous();
    nor_write_enable();
    nor_select(false);
    nor_send_byte(opcode);
    nor_send_address(offset);
    nor_select(true);
    flash_cache_drop(flash_address(offset), size);
    nor_wait_ready();
    if (resume)
        nor_resume_continuous();
    nor_leave(0);
    return 0;
}

void nor_wake(void)
{
    nor_enter();
    bool resume = nor_exit_continuous();
    nor_select(false);
    nor_send_byte(RELEASE_POWER_DOWN);
    nor_select(true);
    if (resume)
        nor_resume_continuous();
    nor_leave(0);
}

bool nor_busy(void)
{
    return nor_status_busy();
}

void nor_resume(void)
{
    nor_select(false);
    nor_send_byte(RESUME_ERASE);
    nor_select(true);
}

void nor_suspend(void)
{
    nor_select(false);
    nor_send_byte(SUSPEND_ERASE);
    nor_select(true);
}

void nor_read_id(void)
{
    enum { JEDEC_ID_BYTES = 3 };
    nor_enter();
    bool resume = nor_exit_continuous();
    nor_select(false);
    nor_send_byte(READ_JEDEC_ID);
    FlashState *flash = &spi_flash.state;
    flash->jedec_id = 0;
    for (unsigned i = 0; i < JEDEC_ID_BYTES; i++) {
        uint8_t byte = nor_receive_byte();
        flash->jedec_id = (flash->jedec_id | byte) << 8;
    }
    nor_select(true);
    if (resume)
        nor_resume_continuous();
    flash->jedec_id >>= 8;
    nor_leave(0);
}
