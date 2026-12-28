#include "storage/vfs.h"
#include "kernel/heap.h"
#include "kernel/interrupt.h"
#include "storage/file.h"
#include <string.h>

enum { INVALID_FILE = -22 };

ListHead mounts = {&mounts, &mounts};

Mount *file_mount(const char *device, const char *path, const char *type, unsigned options,
                  void *argument)
{
    Device *handle = NULL;
    if (device) {
        handle = device_open(device, argument);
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
    interrupt_unlock();
    mutex_create(&mount->mutex);
    for (const FileSystem *fs = file_systems; fs < file_systems_end; ++fs) {
        if (!strcmp(fs->name, type) && !fs->mount(mount, options)) {
            mount->fs = fs;
            mount->path = path;
            interrupt_lock();
            list_insert_tail(&mount->link, &mounts);
            interrupt_unlock();
            return mount;
        }
    }
    if (handle)
        device_close(handle);
    free(mount);
    return NULL;
}

int file_close(StorageFile *file)
{
    int result = mutex_lock(&file->mount->mutex, 0);
    if (!file->mount->active) {
        mutex_unlock(&file->mount->mutex);
        result = INVALID_FILE;
    }
    if (file->mount->fs->close)
        file->mount->fs->close(file);
    if (!result)
        mutex_unlock(&file->mount->mutex);
    Mount *mount = file->mount;
    critical_enter();
    unsigned remaining = --mount->references;
    interrupt_unlock();
    if (!remaining) {
        interrupt_lock();
        list_unlink(&mount->link);
        interrupt_unlock();
        if (mount->fs->unmount)
            mount->fs->unmount(mount);
        free(mount);
    }
    file_release(file);
    return result;
}
