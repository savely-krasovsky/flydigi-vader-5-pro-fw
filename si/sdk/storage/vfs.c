#include "storage/vfs.h"
#include "system/device/device.h"
#include "kernel/interrupt.h"
#include <string.h>

LIST_HEAD(mounts);

struct imount *mount(const char *dev_name, const char *path, const char *fs_type, int cache_num,
                     void *dev_arg)
{
    struct device *handle = NULL;
    if (dev_name) {
        handle = dev_open(dev_name, dev_arg);
        if (!handle)
            return NULL;
    }
    struct imount *point = zalloc(sizeof *point);
    if (!point)
        return NULL;
    point->dev.fd = handle;
    point->avaliable = 1;
    atomic_set(&point->ref, 1);
    os_mutex_create(&point->mutex);
    for (struct vfs_operations *fs = vfs_ops_begin; fs < vfs_ops_end; ++fs) {
        if (!strcmp(fs->fs_type, fs_type) && !fs->mount(point, cache_num)) {
            point->ops = fs;
            point->path = path;
            local_irq_disable();
            list_add_tail(&point->entry, &mounts);
            local_irq_enable();
            return point;
        }
    }
    if (handle)
        dev_close(handle);
    free(point);
    return NULL;
}
