#include "driver/nor.h"
#include "driver/br23.h"
#include "driver/flash.h"
#include "driver/flash_cache.h"
#include "driver/nor_bus.h"
#include "driver/nor_spi.h"
#include "driver/spi_regs.h"
#include "reconstruction/ram.h"

const uint8_t *flash_address(uint32_t offset)
{
    const FlashMap *map = &controller.flash.map;
    return (const uint8_t *)(offset - map->physical + map->mapped);
}

uint32_t flash_offset(const void *address)
{
    const FlashMap *map = &controller.flash.map;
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

bool nor_busy(void)
{
    return nor_status_busy();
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

/* Suspend and resume run inside an existing bus transaction. Power
 * transitions also have to detach and restore mapped reads. */
static void nor_command(uint8_t command)
{
    nor_select(false);
    nor_send_byte(command);
    nor_select(true);
}

static void power_command(uint8_t command)
{
    nor_enter();
    bool resume = nor_exit_continuous();
    nor_command(command);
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
    nor_command(0x7a);
}

void nor_suspend(void)
{
    nor_command(0x75);
}

/* The SDK reserves one sector for an optional SPI overlay. */
extern const uint8_t _SPI_CODE_START[], _SPI_CODE_END[];

int flash_open(Device **device)
{
    if (!controller.flash_ready) {
        if (IO_MAP0 & (1u << 5))
            GPIO_B->direction |= 1u << 4;
        else
            GPIO_D->direction |= 1u << 2;
        SPI0->control &= ~SPI_BIDIRECTIONAL;
        SPI0->control &= ~SPI_WIDTH_MASK;
        IO_MAP1 &= ~(1u << 1);
        mutex_create(&controller.flash_lock);
        controller.flash_ready = 1;
    }
    if (device) {
        *device = &controller.flash_device;
        controller.flash_device.driver = &controller.flash_ready;
    }
    return (uintptr_t)_SPI_CODE_END - (uintptr_t)_SPI_CODE_START > FLASH_SECTOR_BYTES;
}
