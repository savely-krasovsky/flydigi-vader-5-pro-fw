#include "storage/sd_mount.h"
#include "driver/flash.h"
#include "driver/p33.h"
#include "kernel/init.h"
#include "storage/sd_path.h"
#include "storage/sdfile.h"
#include <stddef.h>
#include <string.h>

const char sd_root[] = "mnt/sdfile";

MODULE_VERSION_EXPORT(sdfile, 0x020000);

int sd_start(void)
{
    enum { NO_RECORDS = -252 };
    memset(&sd_image, 0, sizeof sd_image);
    const FlashMap map = boot_state()->map;
    sd_image.map = map;
    const SdEntry *app = (const SdEntry *)map.mapped;
    sd_image.app = app;
    sd_image.resources = (const SdEntry *)(map.mapped + app->size);

    /* The last entry is never the one that is looked for. */
    const SdEntry *volume = (const SdEntry *)(map.mapped + sizeof *app);
    for (;; ++volume) {
        if (volume->last) {
            p33_reset();
            return NO_RECORDS;
        }
        if (!sd_name_compare("vm", volume->name))
            break;
    }

    boot_set_records(volume->start, volume->size);
    flash_open(NULL);
    norflash_ioctl(NULL, FLASH_CONFIGURE, (uintptr_t)boot_state());
    unsigned capacity = 0;
    norflash_ioctl(NULL, FLASH_CAPACITY, (uintptr_t)&capacity);
    file_mount(NULL, sd_root, sdfile_name, 0, NULL);
    return 0;
}
