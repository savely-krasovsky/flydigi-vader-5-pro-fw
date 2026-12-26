#include "storage/sd_mount.h"
#include "driver/flash.h"
#include "driver/p33.h"
#include "storage/sdfile.h"
#include <string.h>

static const char vm_name[] = "vm";
static const char sd_root[] = "mnt/sdfile";

unsigned sd_default_offset(unsigned index)
{
    (void)index;
    return 0x20000;
}

int sd_start(void)
{
    memset(&sd_image, 0, sizeof sd_image);
    sd_image.physical = boot_info.map.physical;
    sd_image.mapped = boot_info.map.mapped;
    sd_image.app = (const SdEntry *)sd_image.mapped;
    sd_image.resources = (const SdEntry *)(sd_image.mapped + sd_image.app->size);

    const SdEntry *volume = sd_image.app + 1;
    for (;; ++volume) {
        if (volume->last) {
            p33_reset();
            return -252;
        }
        if (!sd_name_compare(vm_name, volume->name))
            break;
    }

    boot_info.vm.start = volume->start;
    boot_info.vm.size = volume->size;
    flash_open(NULL);
    flash_control(FLASH_CONFIGURE, (uintptr_t)&boot_info);
    unsigned capacity = 0;
    flash_control(FLASH_CAPACITY, (uintptr_t)&capacity);
    file_mount(NULL, sd_root, sdfile_name, 0, NULL);
    return 0;
}
