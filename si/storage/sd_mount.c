#include "storage/sd_mount.h"
#include "reconstruction/catalog.h"
#include "driver/flash.h"
#include "driver/p33.h"
#include "storage/sdfile.h"
#include <stddef.h>
#include <string.h>

const char sd_root[] = "mnt/sdfile";

unsigned sd_default_offset(unsigned index)
{
    (void)index;
    return 0x20000;
}

int sd_start(void)
{
    memset(&sd_image, 0, sizeof sd_image);
    const FlashMap map = boot_info.map;
    sd_image.map = map;
    const SdEntry *app = (const SdEntry *)map.mapped;
    sd_image.app = app;
    sd_image.resources = (const SdEntry *)(map.mapped + app->size);

    /* A terminator with a matching name is still the end of the directory. */
    const SdEntry *volume = (const SdEntry *)(map.mapped + sizeof *app);
    for (;; ++volume) {
        if (volume->last) {
            p33_reset();
            return -252;
        }
        if (!sd_name_compare(catalog.literals.vm_name, volume->name))
            break;
    }

    boot_info.vm.start = volume->start;
    boot_info.vm.size = volume->size;
    flash_open(NULL);
    flash_control(FLASH_CONFIGURE, (uintptr_t)&boot_info);
    unsigned capacity = 0;
    flash_control(FLASH_CAPACITY, (uintptr_t)&capacity);
    file_mount(NULL, catalog.sd_root, catalog.sdfile_name, 0, NULL);
    return 0;
}
