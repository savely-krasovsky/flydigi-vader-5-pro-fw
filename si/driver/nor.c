#include "driver/nor.h"
#include "driver/flash.h"
#include "driver/flash_cache.h"
#include "driver/nor_bus.h"
#include "driver/nor_spi.h"
#include "reconstruction/ram.h"

const uint8_t *flash_address(uint32_t offset)
{
    FlashMap *map = &controller.flash.map;
    return (const uint8_t *)(map->mapped + offset - map->physical);
}

uint32_t flash_offset(const void *address)
{
    FlashMap *map = &controller.flash.map;
    return map->physical + (uintptr_t)address - map->mapped;
}

void nor_invalidate(uint32_t offset, unsigned length)
{
    nor_enter();
    /* The BR23 flush path issues the CPU trigger before scanning the tags. */
    __asm__ volatile("trigger" ::: "memory");
    flash_cache_drop(flash_address(offset), length);
    nor_leave(0);
}

unsigned nor_read(void *data, uint32_t offset, unsigned length)
{
    nor_enter();
    nor_read_data(data, offset, length, false);
    nor_leave(0);
    return length;
}

void nor_read_id(void)
{
    nor_enter();
    bool resume = nor_exit_continuous();
    nor_select(false);
    nor_send_byte(0x9f);
    FlashState *flash = &controller.flash;
    flash->jedec_id = 0;
    for (unsigned i = 0; i < 3; i++)
        flash->jedec_id = (flash->jedec_id | nor_receive_byte()) << 8;
    nor_select(true);
    if (resume)
        nor_resume_continuous();
    flash->jedec_id >>= 8;
    nor_leave(0);
}

static void write_enable(void)
{
    nor_select(false);
    nor_send_byte(0x06);
    nor_select(true);
}

bool nor_busy(void)
{
    nor_select(false);
    nor_send_byte(0x05);
    uint8_t status = nor_receive_byte();
    nor_select(true);
    return status & 1;
}

static void wait_ready(void)
{
    for (unsigned attempt = 0; attempt < 500000; attempt++) {
        if (!nor_busy())
            break;
        nor_delay(100);
    }
}

int nor_program(const void *data, uint32_t offset, unsigned length, int dma)
{
    if (!length)
        return 0;
    nor_enter();
    bool resume = nor_exit_continuous();
    write_enable();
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
    wait_ready();
    if (resume)
        nor_resume_continuous();
    nor_leave(0);
    return 0;
}

int nor_erase(unsigned command, uint32_t offset)
{
    unsigned size;
    uint8_t opcode;
    switch (command) {
        case ERASE_SECTOR:
            opcode = 0x20;
            size = 4096;
            break;
        case ERASE_BLOCK:
            opcode = 0xd8;
            size = 65536;
            break;
        case ERASE_PAGE:
            opcode = 0x81;
            size = 256;
            break;
        default:
            return -1;
    }

    offset &= -size;
    if (offset == (controller.flash.limit & -size))
        return -1;
    nor_enter();
    bool resume = nor_exit_continuous();
    write_enable();
    nor_select(false);
    nor_send_byte(opcode);
    nor_send_address(offset);
    nor_select(true);
    flash_cache_drop(flash_address(offset), size);
    wait_ready();
    if (resume)
        nor_resume_continuous();
    nor_leave(0);
    return 0;
}

static void power_command(uint8_t command)
{
    nor_enter();
    bool resume = nor_exit_continuous();
    nor_select(false);
    nor_send_byte(command);
    nor_select(true);
    if (resume)
        nor_resume_continuous();
    nor_leave(0);
}

void nor_sleep(void)
{
    power_command(0xb9);
}

void nor_wake(void)
{
    power_command(0xab);
}

void nor_resume(void)
{
    nor_select(false);
    nor_send_byte(0x7a);
    nor_select(true);
}

void nor_suspend(void)
{
    nor_select(false);
    nor_send_byte(0x75);
    nor_select(true);
}
