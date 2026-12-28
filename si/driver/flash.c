#include "driver/flash.h"
#include "driver/br23.h"
#include "driver/flash_program.h"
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
