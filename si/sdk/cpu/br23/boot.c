#include "driver/boot.h"

extern BootInfo boot_info;

const BootInfo *boot_state(void)
{
    return &boot_info;
}

void boot_set_records(uint32_t start, uint32_t size)
{
    boot_info.vm.start = start;
    boot_info.vm.size = size;
}
