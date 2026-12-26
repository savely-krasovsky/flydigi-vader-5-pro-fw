#ifndef SI_BOOT_H
#define SI_BOOT_H

#include <stddef.h>
#include <stdint.h>

/* BR23 bootloader handoff. The application fills in the VM partition
 * after mounting the flash filesystem. The trim word comes from eFuse. */
typedef struct {
    uint8_t alignment;
    uint32_t start, reserved, size;
} VmPartition;

typedef struct {
    VmPartition vm;
    uint32_t flash_base, application, flash_size;
    uint16_t chip_id, trim;
    uint8_t address[6];
    uint16_t address_crc;
} BootInfo;

_Static_assert(sizeof(VmPartition) == 16 && offsetof(VmPartition, size) == 12, "VM partition");
_Static_assert(sizeof(BootInfo) == 40 && offsetof(BootInfo, application) == 20 &&
                   offsetof(BootInfo, trim) == 30 && offsetof(BootInfo, address) == 32,
               "bootloader handoff");

extern BootInfo boot_info;

#endif
