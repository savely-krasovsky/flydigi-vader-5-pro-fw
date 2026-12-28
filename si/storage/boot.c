#include "driver/boot.h"
#include "storage/sdfile.h"

void boot_accept(const BootParameters *parameters)
{
    boot_set_handoff(parameters, parameters->image->size, parameters->image->alignment);
}
