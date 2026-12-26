#include "storage/vfs.h"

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
