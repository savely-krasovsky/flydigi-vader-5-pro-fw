#include "storage/vfs.h"
#include "storage/sdfile.h"
#include "system/heap.h"
#include "system/interrupt.h"
#include <string.h>

enum { NO_DEVICE = -19, INVALID_FILE = -22 };

static ListHead mounts = {&mounts, &mounts};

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
    for (unsigned i = 0; i < FILE_SYSTEMS; ++i) {
        const FileSystem *fs = &file_systems[i];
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

static Mount *find_mount(const char *path)
{
    interrupt_lock();
    for (ListHead *link = mounts.next; link != &mounts; link = link->next) {
        Mount *mount = (Mount *)((uint8_t *)link - offsetof(Mount, link));
        if (mount->active && !memcmp(mount->path, path, strlen(mount->path))) {
            interrupt_unlock();
            return mount;
        }
    }
    interrupt_unlock();
    return NULL;
}

static void file_release(StorageFile *file)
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
    StorageFile *file = NULL;
    if (mount->active) {
        if (result != WAIT_OK)
            return NULL;
        Volume *volume = find_volume(mount, path + strlen(mount->path));
        if (!volume)
            goto done;
        file = malloc(sizeof *file);
        if (!file)
            goto done;
        file->mount = mount;
        file->volume = volume;
        file->device = &mount->device;
        if (mount->fs->open) {
            const char *suffix = path + strlen(mount->path) + strlen(volume->name) + 1;
            if (mount->fs->open(file, suffix, mode)) {
                file_release(file);
                file = NULL;
                goto done;
            }
        }
        critical_enter();
        ++mount->references;
        interrupt_unlock();
    }
done:
    mutex_unlock(&mount->mutex);
    return file;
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
        list_detach(&mount->link);
        interrupt_unlock();
        if (mount->fs->unmount)
            mount->fs->unmount(mount);
        free(mount);
    }
    file_release(file);
    return result;
}

int file_seek(StorageFile *file, int offset, int origin)
{
    WaitResult wait = mutex_lock(&file->mount->mutex, 0);
    int result = NO_DEVICE;
    if (file->mount->active) {
        if (wait != WAIT_OK)
            return NO_DEVICE;
        result = file->mount->fs->seek ? file->mount->fs->seek(file, offset, origin) : 0;
    }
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

int file_read(StorageFile *file, void *data, unsigned length)
{
    int result = 0;
    WaitResult wait = mutex_lock(&file->mount->mutex, 0);
    if (file->mount->active) {
        if (wait != WAIT_OK)
            return 0;
        if (file->mount->fs->read)
            result = file->mount->fs->read(file, data, length);
    }
    mutex_unlock(&file->mount->mutex);
    return result;
}
