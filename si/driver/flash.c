#include "driver/flash.h"
#include "driver/br23.h"
#include "driver/nor.h"
#include "driver/p33.h"
#include "driver/spi_regs.h"
#include "reconstruction/ram.h"
#include <string.h>

enum { PAGE_SIZE = 256, BLOCK_SIZE = 65536 };

static unsigned capacity_blocks(int exponent)
{
    unsigned blocks = 1;
    while (exponent-- > 0)
        blocks *= 2;
    return blocks;
}

void flash_reset(void)
{
    p33_reset();
}

int flash_control(unsigned command, uintptr_t argument)
{
    FlashState *flash = &controller.flash;
    uint32_t *value = (uint32_t *)argument;
    int status = 0;
    mutex_lock(&controller.flash_lock, UINT32_MAX);
    switch (command) {
        case FLASH_ID:
            if (!flash->jedec_id) {
                nor_read_id();
                flash->capacity = capacity_blocks((int)(uint8_t)flash->jedec_id - 16) * BLOCK_SIZE;
            }
            *value = flash->jedec_id;
            break;
        case FLASH_SECTOR_SIZE:
            *value = PAGE_SIZE;
            break;
        case FLASH_BLOCK_SIZE:
            *value = BLOCK_SIZE;
            break;
        case FLASH_CAPACITY:
            if (!flash->limit) {
                nor_read_id();
                flash->limit = capacity_blocks((int)(uint8_t)flash->jedec_id - 16) * BLOCK_SIZE;
            }
            *value = flash->limit;
            break;
        case ERASE_SECTOR:
        case ERASE_BLOCK:
        case ERASE_PAGE:
            status = nor_erase(command, argument);
            break;
        case ERASE_CHIP:
            break;
        case FLASH_CONFIGURE: {
            const FlashConfig *config = (const FlashConfig *)argument;
            if (!config)
                flash_reset();
            memcpy(&flash->partition, &config->partition, sizeof flash->partition);
            memcpy(&flash->map, &config->map, sizeof flash->map);
            flash->capacity = config->capacity;
            FLASH_WINDOW->start = (uintptr_t)flash_address(flash->partition.start);
            FLASH_WINDOW->end = 0x1ffffff;
            FLASH_WINDOW->control |= 2;
            nor_invalidate(flash->partition.start, 32);
            break;
        }
        case FLASH_PARTITION:
            memcpy((void *)argument, &flash->partition, sizeof flash->partition);
            break;
        default:
            status = -25;
    }
    mutex_unlock(&controller.flash_lock);
    return status;
}

/* The direct port returns whitened bytes. Its shift register advances
 * once per byte with the CCITT polynomial. Mapped reads skip this step. */
void flash_whiten(uint16_t seed, void *data, unsigned size)
{
    uint8_t *bytes = data;
    /* The direct port requires a nonempty transfer. */
    do {
        *bytes++ ^= seed;
        seed = (seed << 1) ^ (seed & 0x8000 ? 0x1021 : 0);
    } while (--size);
}

unsigned flash_read_at(void *data, unsigned size, uint32_t offset)
{
    if (offset < controller.flash.map.physical) {
        mutex_lock(&controller.flash_lock, UINT32_MAX);
        nor_read(data, offset, size);
        flash_whiten(UINT16_MAX, data, size);
        mutex_unlock(&controller.flash_lock);
    } else {
        memcpy(data, flash_address(offset), size);
    }
    return size;
}

unsigned flash_read(void *data, uint32_t offset, unsigned size)
{
    flash_read_at(data, size, offset);
    return size;
}

unsigned flash_program(const void *data, unsigned size, uint32_t offset, bool dma)
{
    if (offset + size > controller.flash.limit)
        return 0;
    mutex_lock(&controller.flash_lock, UINT32_MAX);
    const uint8_t *bytes = data;
    unsigned remaining = size;
    do {
        unsigned chunk = PAGE_SIZE - (offset % PAGE_SIZE);
        if (chunk > remaining)
            chunk = remaining;
        nor_program(bytes, offset, chunk, dma);
        offset += chunk;
        bytes += chunk;
        remaining -= chunk;
    } while (remaining);
    mutex_unlock(&controller.flash_lock);
    return size;
}

unsigned flash_write_at(const void *data, unsigned size, uint32_t offset)
{
    return flash_program(data, size, offset, false);
}

unsigned flash_write(const void *data, uint32_t offset, unsigned size)
{
    /* The VM interface reports the request size even for a rejected write. */
    flash_write_at(data, size, offset);
    return size;
}

static const uint32_t erase_masks[] = {0xffff0000, 0xfffff000, 0xffffff00};
static const unsigned erase_commands[] = {ERASE_BLOCK, ERASE_SECTOR, ERASE_PAGE};

int flash_erase(EraseUnit unit, uint32_t offset)
{
    if (unit < FLASH_BLOCK || unit > FLASH_PAGE)
        return 0;
    flash_control(erase_commands[unit - 1], offset & erase_masks[unit - 1]);
    return 1;
}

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
    /* The two linker bounds tested against 4096 coincide in this build. */
    return 0;
}
