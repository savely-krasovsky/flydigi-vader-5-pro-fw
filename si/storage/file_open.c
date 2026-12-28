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
