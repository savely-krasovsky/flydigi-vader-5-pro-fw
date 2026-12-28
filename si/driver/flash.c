#include "driver/flash.h"
#include "driver/br23.h"
#include "driver/flash_cache.h"
#include "driver/flash_state.h"
#include "driver/nor.h"
#include "driver/p33.h"
#include <string.h>

SpiFlash spi_flash;

unsigned flash_capacity_blocks(int exponent)
{
    unsigned blocks = 1;
    for (int i = 1; i <= exponent; i++)
        blocks *= 2;
    return blocks;
}

void flash_reset(void)
{
    p33_reset();
}

int flash_control(unsigned command, uintptr_t argument)
{
    FlashState *flash = &spi_flash.state;
    uint32_t *value = (uint32_t *)argument;
    int status = 0;
    mutex_lock(&spi_flash.lock, UINT32_MAX);
    switch (command) {
        case FLASH_ID:
            if (!flash->jedec_id) {
                nor_read_id();
                flash->capacity =
                    flash_capacity_blocks((int)(uint8_t)flash->jedec_id - 16) * FLASH_BLOCK_BYTES;
            }
            *value = flash->jedec_id;
            break;
        case FLASH_SECTOR_SIZE:
            *value = FLASH_PAGE_BYTES;
            break;
        case FLASH_BLOCK_SIZE:
            *value = FLASH_BLOCK_BYTES;
            break;
        case FLASH_CAPACITY:
            if (!flash->limit) {
                nor_read_id();
                flash->limit =
                    flash_capacity_blocks((int)(uint8_t)flash->jedec_id - 16) * FLASH_BLOCK_BYTES;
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
            uint32_t start = flash->partition.start;
            FLASH_WINDOW->start = (uintptr_t)flash_address(start);
            FLASH_WINDOW->end = 0x1ffffff;
            FLASH_WINDOW->control |= 2;
            nor_invalidate(start, 32);
            break;
        }
        case FLASH_PARTITION:
            memcpy((void *)argument, &flash->partition, sizeof flash->partition);
            break;
        default:
            status = -25;
    }
    mutex_unlock(&spi_flash.lock);
    return status;
}

/* The direct port returns whitened bytes. Its shift register advances
 * once per byte with the CCITT polynomial. Mapped reads skip this step. */
void flash_whiten(uint16_t initial, void *data, unsigned size)
{
    uint16_t mask = initial;
    unsigned state = initial;
    uint8_t *bytes = data;
    /* Direct transfers are nonempty. Only the low 16 bits feed back
     * into the next step, at polynomial positions 12, 5 and 0. */
    for (;;) {
        *bytes++ ^= mask;
        if (!--size)
            return;
        uint16_t taps = state;
        unsigned feedback = taps >> 15;
        unsigned tap12 = (taps >> 11) ^ feedback;
        unsigned tap5 = (taps >> 4) ^ feedback;
        state =
            ((state << 1) & ~0x1021u) | feedback | ((tap12 << 12) & 0x1000) | ((tap5 << 5) & 0x20);
        mask = (uint8_t)state;
    }
}

unsigned flash_read_at(void *data, unsigned size, uint32_t offset)
{
    if (offset < spi_flash.state.map.physical) {
        mutex_lock(&spi_flash.lock, UINT32_MAX);
        nor_read(data, offset, size);
        flash_whiten(UINT16_MAX, data, size);
        mutex_unlock(&spi_flash.lock);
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

#pragma code_seg(".ram_code.nor")

const uint8_t *flash_address(uint32_t offset)
{
    const FlashMap *map = &spi_flash.state.map;
    return (const uint8_t *)(offset - map->physical + map->mapped);
}

enum { CACHE_ACCESS = 7u << 8 };

void flash_cache_drop(const void *address, unsigned length)
{
    unsigned saved = CACHE_CONTROL;
    CACHE_CONTROL &= ~CACHE_ACCESS;

    uintptr_t first = (uintptr_t)address & -CACHE_LINE;
    unsigned offset = (uintptr_t)address - first;
    if (offset && length > CACHE_LINE - offset)
        length += offset;
    uintptr_t end = first + ((length + CACHE_LINE - 1) & -CACHE_LINE);

    /* The scan includes both adjoining lines if they touch the interval. */
    volatile uint32_t *tag = CACHE_TAGS;
    for (unsigned set = 0; set < CACHE_SETS; set++) {
        for (uint8_t way = 0; way < CACHE_WAYS; ++way) {
            uintptr_t line = ((*tag & 0x1fff) << 12) + set * CACHE_LINE;
            if (line <= end && line + CACHE_LINE >= first)
                *tag = 0;
            ++tag;
        }
    }
    CACHE_CONTROL = saved;
}
