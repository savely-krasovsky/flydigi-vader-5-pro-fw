#include "storage/file.h"
#include "kernel/heap.h"
#include "kernel/interrupt.h"
#include "storage/vfs.h"
#include <string.h>

static Mount *find_mount(const char *path)
{
    interrupt_lock();
    for (ListHead *link = mounts.next; link != &mounts; link = link->next) {
        Mount *mount = (Mount *)((uintptr_t)link - offsetof(Mount, link));
        if (mount->active && !memcmp(mount->path, path, strlen(mount->path))) {
            interrupt_unlock();
            return mount;
        }
    }
    interrupt_unlock();
    return NULL;
}

void file_release(StorageFile *file)
{
    free(file);
}

static Volume *find_volume(Mount *mount, const char *relative)
{
    /* Skip the separator. The original accepts a matching prefix. */
    for (Volume *volume = &mount->first; volume; volume = volume->next) {
        unsigned i = 0;
        while (volume->name[i] == relative[i + 1]) {
            if (!volume->name[++i])
                return volume;
        }
    }
    return NULL;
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
        Volume *volume = find_volume(mount, path + strlen(mount->path));
        if (!volume)
            goto done;
        StorageFile *file = malloc(sizeof *file);
        if (!file)
            goto done;
        file->mount = mount;
        file->volume = volume;
        file->device = &mount->device;
        FileOpen open = mount->fs->open;
        if (open) {
            size_t length = strlen(volume->name);
            const char *suffix = path + strlen(mount->path) + length + 1;
            if (open(file, suffix, mode)) {
                file_release(file);
                goto done;
            }
        }
        critical_enter();
        ++mount->references;
        interrupt_unlock();
        opened = file;
    }
done:
    mutex_unlock(&mount->mutex);
    return opened;
}

enum { NO_DEVICE = -19 };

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
