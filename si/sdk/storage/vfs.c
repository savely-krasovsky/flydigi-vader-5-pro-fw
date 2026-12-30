#include "storage/vfs.h"
#include "kernel/heap.h"
#include "kernel/interrupt.h"
#include <string.h>

ListHead mounts = {&mounts, &mounts};

Mount *file_mount(const char *device, const char *path, const char *type, unsigned options,
                  void *argument)
{
    struct device *handle = NULL;
    if (device) {
        handle = dev_open(device, argument);
        if (!handle)
            return NULL;
    }
    Mount *mount = heap_zero(sizeof *mount);
    if (!mount)
        return NULL;
    mount->device.handle = handle;
    mount->active = 1;
    critical_enter();
    mount->references = 1;
    local_irq_enable();
    mutex_create(&mount->mutex);
    for (const FileSystem *fs = file_systems; fs < file_systems_end; ++fs) {
        if (!strcmp(fs->name, type) && !fs->mount(mount, options)) {
            mount->fs = fs;
            mount->path = path;
            local_irq_disable();
            list_insert_tail(&mount->link, &mounts);
            local_irq_enable();
            return mount;
        }
    }
    if (handle)
        dev_close(handle);
    free(mount);
    return NULL;
}
