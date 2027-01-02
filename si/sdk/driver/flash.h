#ifndef SI_FLASH_H
#define SI_FLASH_H

#include "driver/boot.h"
#include "system/device/device.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { FLASH_PAGE_BYTES = 256, FLASH_SECTOR_BYTES = 4096, FLASH_BLOCK_BYTES = 65536 };

/* Commands of norflash_ioctl(). */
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
void flash_reset(void);
/* Convert the JEDEC capacity exponent after subtracting log2(block size). */
unsigned flash_capacity_blocks(int exponent);
void flash_whiten(uint16_t seed, void *data, unsigned size);
void flash_cache_drop(const void *address, unsigned length);

int norflash_open(const char *name, struct device **device, void *arg);
int norflash_read(struct device *device, void *data, unsigned size, uint32_t offset);
int norflash_write(struct device *device, const void *data, unsigned size, uint32_t offset);
int norflash_dma_write(struct device *device, const void *data, unsigned size, uint32_t offset);
int norflash_ioctl(struct device *device, unsigned command, uintptr_t argument);

/* The VM and updater use the SFC argument order (address before length). */
typedef enum { FLASH_BLOCK = 1, FLASH_SECTOR, FLASH_PAGE } EraseUnit;
uint8_t sfc_erase(EraseUnit unit, uint32_t offset);
unsigned sfc_read(void *data, uint32_t offset, unsigned size);
unsigned sfc_write(const void *data, uint32_t offset, unsigned size);
unsigned sfc_dma_write(const void *data, uint32_t offset, unsigned size);

#endif
