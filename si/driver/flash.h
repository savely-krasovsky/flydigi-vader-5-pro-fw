#ifndef SI_FLASH_H
#define SI_FLASH_H

#include "system/boot.h"
#include <stdbool.h>

enum {
    FLASH_ID = 100,
    FLASH_SECTOR_SIZE,
    FLASH_BLOCK_SIZE,
    FLASH_CAPACITY,
    ERASE_SECTOR = 200,
    ERASE_BLOCK,
    ERASE_CHIP = 203,
    ERASE_PAGE,
    FLASH_CONFIGURE = 0x40045601,
    FLASH_PARTITION = 0x40045602
};

typedef struct {
    uint32_t physical;
    uintptr_t mapped;
} FlashMap;

typedef struct {
    VmPartition partition;
    FlashMap map;
    uint32_t capacity;
} FlashConfig;

typedef struct {
    uint32_t capacity, limit, jedec_id;
    VmPartition partition;
    FlashMap map;
} FlashState;

_Static_assert(sizeof(FlashConfig) == 28 && offsetof(FlashConfig, capacity) == 24,
               "flash settings");
_Static_assert(sizeof(FlashState) == 36 && offsetof(FlashState, partition) == 12 &&
                   offsetof(FlashState, map) == 28,
               "flash geometry");

const uint8_t *flash_address(uint32_t offset);
uint32_t flash_offset(const void *address);
typedef enum { FLASH_BLOCK = 1, FLASH_SECTOR, FLASH_PAGE } EraseUnit;
int flash_erase(EraseUnit unit, uint32_t offset);
void flash_reset(void);
int flash_control(unsigned command, uintptr_t argument);
unsigned flash_read_at(void *data, unsigned size, uint32_t offset);
unsigned flash_program(const void *data, unsigned size, uint32_t offset, bool dma);
unsigned flash_write_at(const void *data, unsigned size, uint32_t offset);
unsigned flash_read(void *data, uint32_t offset, unsigned size);
unsigned flash_write(const void *data, uint32_t offset, unsigned size);
void flash_whiten(uint16_t seed, void *data, unsigned size);

#endif
