#include "storage/file.h"
#include "kernel/heap.h"
#include "kernel/interrupt.h"
#include "storage/vfs.h"
#include <string.h>

enum { NO_DEVICE = -19, INVALID_FILE = -22 };

static Mount *find_mount(const char *path)
{
    local_irq_disable();
    for (ListHead *link = mounts.next; link != &mounts; link = link->next) {
        Mount *mount = (Mount *)((uintptr_t)link - offsetof(Mount, link));
        if (mount->active && !memcmp(mount->path, path, strlen(mount->path))) {
            local_irq_enable();
            return mount;
        }
    }
    local_irq_enable();
    return NULL;
}

void file_release(StorageFile *file)
{
    free(file);
}

static Volume *find_volume(Mount *mount, const char *relative)
{
    /* Skip the separator. A longer name that starts with the volume fits too. */
    for (Volume *volume = &mount->first; volume; volume = volume->next) {
        unsigned i = 0;
        while (volume->name[i] == relative[i + 1]) {
            if (!volume->name[++i])
                return volume;
        }
    }
    return NULL;
}

/* The caller holds the lock of the mount. */
static StorageFile *open_locked(Mount *mount, const char *path, const char *mode)
{
    const char *relative = path + strlen(mount->path);
    Volume *volume = find_volume(mount, relative);
    if (!volume)
        return NULL;
    StorageFile *file = malloc(sizeof *file);
    if (!file)
        return NULL;
    file->mount = mount;
    file->volume = volume;
    file->device = &mount->device;
    FileOpen open = mount->fs->open;
    if (open && open(file, relative + strlen(volume->name) + 1, mode)) {
        file_release(file);
        return NULL;
    }
    critical_enter();
    ++mount->references;
    local_irq_enable();
    return file;
}

StorageFile *file_open(const char *path, const char *mode)
{
    Mount *mount = find_mount(path);
    if (!mount)
        return NULL;
    WaitResult result = mutex_lock(&mount->mutex, 0);
    StorageFile *opened = NULL;
    if (mount->active) {
        if (result != WAIT_OK)
            return NULL;
        opened = open_locked(mount, path, mode);
    }
    mutex_unlock(&mount->mutex);
    return opened;
}

void file_attributes(StorageFile *file, FileAttributes *attributes)
{
    WaitResult result = mutex_lock(&file->mount->mutex, 0);
    if (file->mount->active) {
        if (result != WAIT_OK)
            return;
        attributes->flags = 0;
        if (file->mount->fs->attributes)
            file->mount->fs->attributes(file, attributes);
    }
    mutex_unlock(&file->mount->mutex);
}

int file_seek(StorageFile *file, int offset, int origin)
{
    WaitResult wait = mutex_lock(&file->mount->mutex, 0);
    if (!file->mount->active) {
        mutex_unlock(&file->mount->mutex);
        return NO_DEVICE;
    }
    if (wait != WAIT_OK)
        return NO_DEVICE;
    int result = file->mount->fs->seek ? file->mount->fs->seek(file, offset, origin) : 0;
    mutex_unlock(&file->mount->mutex);
    return result;
}

int file_write(StorageFile *file, const void *data, unsigned length)
{
    int result = 0;
    WaitResult wait = mutex_lock(&file->mount->mutex, 0);
    if (file->mount->active) {
        if (wait != WAIT_OK)
            return 0;
        if (file->mount->fs->write)
            result = file->mount->fs->write(file, data, length);
    }
    mutex_unlock(&file->mount->mutex);
    return result;
}

int file_close(StorageFile *file)
{
    int result = (int)mutex_lock(&file->mount->mutex, 0);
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
    local_irq_enable();
    if (!remaining) {
        local_irq_disable();
        list_unlink(&mount->link);
        local_irq_enable();
        if (mount->fs->unmount)
            mount->fs->unmount(mount);
        free(mount);
    }
    file_release(file);
    return result;
}

StorageFile *record_file_open(const char *path)
{
    return file_open(path, "r");
}

void record_file_close(StorageFile *file)
{
    if (file)
        file_close(file);
}
