#ifndef SI_BOOT_H
#define SI_BOOT_H

#include "driver/br23.h"
#include "driver/p33.h"
#include <stddef.h>
#include <stdint.h>

/* The smallest erase that the flash allows, in pages. */
enum { ERASE_BY_PAGE = 1, ERASE_BY_SECTOR = 16 };

/* What the loader hands over. sd_start() fills in the partition of the
 * records. alignment is ERASE_BY_PAGE or ERASE_BY_SECTOR. */
typedef struct {
    uint8_t alignment;
    uint32_t start, reserved, size;
} VmPartition;

typedef struct {
    uint32_t physical;
    uintptr_t mapped;
} FlashMap;

enum { BOOT_ADDRESS_BYTES = 6 };

typedef struct {
    uint8_t bytes[BOOT_ADDRESS_BYTES];
    uint16_t crc;
} BootAddress;

/* The upper bits of trim correct the reference voltage, the lower four the
 * full voltage of the charger. */
typedef struct {
    VmPartition vm;
    FlashMap map;
    uint32_t flash_size;
    uint16_t chip_id, trim;
    BootAddress address;
} BootInfo;

_Static_assert(sizeof(FlashMap) == 8 && sizeof(BootAddress) == 8, "boot fields");
_Static_assert(sizeof(VmPartition) == 16 && offsetof(VmPartition, size) == 12, "VM partition");
_Static_assert(sizeof(BootInfo) == 40 && offsetof(BootInfo, map) == 16 &&
                   offsetof(BootInfo, trim) == 30 && offsetof(BootInfo, address) == 32,
               "bootloader handoff");

typedef struct {
    const struct SdEntry *image;
    FlashMap map;
    uint16_t chip_id, trim;
    BootAddress address;
} BootParameters;

_Static_assert(sizeof(BootParameters) == 24 && offsetof(BootParameters, chip_id) == 12 &&
                   offsetof(BootParameters, address) == 16,
               "boot parameters");

/* Service mode is requested by Main or by the USB maintenance command. */
static inline _Noreturn void board_boot_service(void)
{
    enum { BOOT_SERVICE = 2 };
    nvram_set_boot_state(BOOT_SERVICE);
    p33_and(P3_ANA_LAT, 0xff);
    POWER_CONTROL |= RESET_CPU;
    for (;;) {
    }
}

/* What the loader handed over, and the partition of the records. */
const BootInfo *boot_state(void);
void boot_set_handoff(const BootParameters *parameters, uint32_t size, uint8_t alignment);
void boot_set_records(uint32_t start, uint32_t size);

uint16_t battery_trim(void);
void boot_accept(const BootParameters *parameters);

/* The board hooks called by reset.S before the kernel starts. */
void board_early_init(void);
int board_boot_check(void);
/* Runs between platform and application initcalls. */
void board_init(void);

#endif
