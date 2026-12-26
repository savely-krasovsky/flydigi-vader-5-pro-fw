#include "system/boot.h"
#include "storage/sdfile.h"
#include <string.h>

void boot_accept(const BootParameters *parameters)
{
    memcpy(&boot_info.map, &parameters->map, sizeof boot_info.map);
    boot_info.flash_size = parameters->image->size;
    boot_info.vm.alignment = parameters->image->alignment;
    boot_info.chip_id = parameters->chip_id;
    boot_info.trim = parameters->trim;
    memcpy(&boot_info.address, &parameters->address, sizeof boot_info.address);
}
