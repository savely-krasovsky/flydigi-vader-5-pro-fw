#include "driver/flash.h"
#include "base/state.h"
#include "driver/br23.h"
#include "cpu/br23/flash_state.h"
#include "cpu/br23/nor_spi.h"
#include "driver/nor.h"
#include "driver/p33.h"
#include "kernel/mutex.h"
#include <string.h>

SpiFlash spi_flash;

MODULE_STATE struct {
    uint8_t ready;
    struct device device;
} nor_state;

enum { CACHE_SETS = 128, CACHE_WAYS = 4, CACHE_LINE = 32 };
#define CACHE_TAGS ((volatile uint32_t *)0xfc000)

int flash_open(struct device **device)
{
    if (!nor_state.ready) {
        /* The data input of SPI0 is PB4 or PD2. */
        if (JL_IOMAP->CON0 & (1u << 5))
            JL_PORTB->DIR |= 1u << 4;
        else
            JL_PORTD->DIR |= 1u << 2;
        JL_SPI0->CON &= ~SPI_BIDIRECTIONAL;
        JL_SPI0->CON &= ~SPI_WIDTH_MASK;
        JL_IOMAP->CON1 &= ~(1u << 1);
        os_mutex_create(&spi_flash.lock);
        nor_state.ready = 1;
    }
    if (device) {
        *device = &nor_state.device;
        nor_state.device.driver_data = &nor_state.ready;
    }
    return 0;
}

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

/* The last byte of the JEDEC id is the logarithm of the size in bytes. */
static uint32_t read_capacity(void)
{
    enum { BLOCK_SHIFT = 16 };
    nor_read_id();
    int exponent = (uint8_t)spi_flash.state.jedec_id;
    return flash_capacity_blocks(exponent - BLOCK_SHIFT) * FLASH_BLOCK_BYTES;
}

static void flash_configure(const FlashConfig *config)
{
    enum { MAPPED_END = 0x1ffffff };
    FlashState *flash = &spi_flash.state;
    if (!config)
        flash_reset();
    /* NOLINTNEXTLINE(clang-analyzer-unix.cstring.NullArg): the reset ends this */
    memcpy(&flash->partition, &config->partition, sizeof flash->partition);
    memcpy(&flash->map, &config->map, sizeof flash->map);
    flash->capacity = config->capacity;
    uint32_t start = flash->partition.start;
    JL_SFCENC->UNENC_ADRL = (uintptr_t)flash_address(start);
    JL_SFCENC->UNENC_ADRH = MAPPED_END;
    JL_SFCENC->CON |= 2;
    nor_invalidate(start, CACHE_LINE);
}

int norflash_ioctl(struct device *device, unsigned command, uintptr_t argument)
{
    (void)device;
    return flash_control(command, argument);
}

int flash_control(unsigned command, uintptr_t argument)
{
    enum { UNKNOWN_COMMAND = -25 };
    FlashState *flash = &spi_flash.state;
    uint32_t *value = (uint32_t *)argument;
    int status = 0;
    os_mutex_pend(&spi_flash.lock, -1);
    switch (command) {
        case FLASH_ID:
            if (!flash->jedec_id)
                flash->capacity = read_capacity();
            *value = flash->jedec_id;
            break;
        case FLASH_SECTOR_SIZE:
            *value = FLASH_PAGE_BYTES;
            break;
        case FLASH_BLOCK_SIZE:
            *value = FLASH_BLOCK_BYTES;
            break;
        case FLASH_CAPACITY:
            if (!flash->limit)
                flash->limit = read_capacity();
            *value = flash->limit;
            break;
        case ERASE_SECTOR:
        case ERASE_BLOCK:
        case ERASE_PAGE:
            status = nor_erase(command, argument);
            break;
        case ERASE_CHIP:
            break;
        case FLASH_CONFIGURE:
            flash_configure((const FlashConfig *)argument);
            break;
        case FLASH_PARTITION:
            memcpy((void *)argument, &flash->partition, sizeof flash->partition);
            break;
        default:
            status = UNKNOWN_COMMAND;
            break;
    }
    os_mutex_post(&spi_flash.lock);
    return status;
}

/* The direct port returns whitened bytes. Its shift register advances
 * once per byte with the CCITT polynomial. Mapped reads skip this step. */
void flash_whiten(uint16_t seed, void *data, unsigned size)
{
    uint16_t mask = seed;
    unsigned state = seed;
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
        os_mutex_pend(&spi_flash.lock, -1);
        nor_read(data, offset, size);
        flash_whiten(UINT16_MAX, data, size);
        os_mutex_post(&spi_flash.lock);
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

/* The rest runs from RAM: the NOR driver calls it with the flash off. */
#pragma code_seg(".ram_code.nor")

uint32_t flash_offset(const void *address)
{
    const FlashMap *map = &spi_flash.state.map;
    return map->physical + (uintptr_t)address - map->mapped;
}

const uint8_t *flash_address(uint32_t offset)
{
    const FlashMap *map = &spi_flash.state.map;
    return (const uint8_t *)(offset - map->physical + map->mapped);
}

/* Drop the cached lines of a range that the flash no longer holds. */
void flash_cache_drop(const void *address, unsigned length)
{
    enum { CACHE_ACCESS = 7u << 8, TAG_MASK = 0x1fff, TAG_SHIFT = 12 };
    unsigned saved = JL_DSP->CON;
    JL_DSP->CON &= ~CACHE_ACCESS;

    uintptr_t first = (uintptr_t)address & -CACHE_LINE;
    unsigned offset = (uintptr_t)address - first;
    if (offset && length > CACHE_LINE - offset)
        length += offset;
    uintptr_t end = first + ((length + CACHE_LINE - 1) & -CACHE_LINE);

    /* The scan includes both adjoining lines if they touch the interval. */
    volatile uint32_t *tag = CACHE_TAGS;
    for (unsigned set = 0; set < CACHE_SETS; set++) {
        for (uint8_t way = 0; way < CACHE_WAYS; ++way) {
            uintptr_t line = ((*tag & TAG_MASK) << TAG_SHIFT) + set * CACHE_LINE;
            if (line <= end && line + CACHE_LINE >= first)
                *tag = 0;
            ++tag;
        }
    }
    JL_DSP->CON = saved;
}
