#include "storage/sd_path.h"
#include "storage/sd_mount.h"
#include "driver/flash.h"
#include "driver/cpu/br23/asm/power_interface.h"
#include "storage/sdfile.h"
#include <stddef.h>
#include <string.h>
#include <system/generic/version.h>

static const char sd_root[] = SDFILE_MOUNT_PATH;

MODULE_VERSION_EXPORT(sdfile, 0x020000);

int sd_start(void)
{
    memset(&sd_image, 0, sizeof sd_image);
    const FlashMap map = boot_state()->map;
    sd_image.map = map;
    const struct sdfile_file_head *app = (const struct sdfile_file_head *)map.mapped;
    sd_image.app = app;
    sd_image.resources = (const struct sdfile_file_head *)(map.mapped + app->len);

    /* The last entry is never the one that is looked for. */
    const struct sdfile_file_head *volume =
        (const struct sdfile_file_head *)(map.mapped + sizeof *app);
    for (;; ++volume) {
        if (volume->index) {
            p33_soft_reset();
            return SDFILE_VM_NOT_FIND;
        }
        if (!sd_name_compare("vm", volume->name))
            break;
    }

    boot_set_records(volume->addr, volume->len);
    norflash_open(NULL, NULL, NULL);
    norflash_ioctl(NULL, FLASH_CONFIGURE, (uintptr_t)boot_state());
    unsigned capacity = 0;
    norflash_ioctl(NULL, FLASH_CAPACITY, (uintptr_t)&capacity);
    mount(NULL, sd_root, sdfile_name, 0, NULL);
    return 0;
}
