#include "storage/vfs.h"
#include "kernel/interrupt.h"
#include <string.h>

enum { NO_DEVICE = -19, INVALID_FILE = -22 };

static struct imount *find_mount(const char *path)
{
    local_irq_disable();
    for (struct list_head *link = mounts.next; link != &mounts; link = link->next) {
        struct imount *mount = list_entry(link, struct imount, entry);
        if (mount->avaliable && !memcmp(mount->path, path, strlen(mount->path))) {
            local_irq_enable();
            return mount;
        }
    }
    local_irq_enable();
    return NULL;
}

static struct vfs_partition *find_volume(struct imount *mount, const char *relative)
{
    /* Skip the separator. A longer name that starts with the volume fits too. */
    for (struct vfs_partition *volume = &mount->part; volume; volume = volume->next) {
        unsigned i = 0;
        while (volume->dir[i] == relative[i + 1]) {
            if (!volume->dir[++i])
                return volume;
        }
    }
    return NULL;
}

/* The caller holds the lock of the mount. */
static FILE *open_locked(struct imount *mount, const char *path, const char *mode)
{
    const char *relative = path + strlen(mount->path);
    struct vfs_partition *volume = find_volume(mount, relative);
    if (!volume)
        return NULL;
    FILE *file = malloc(sizeof(FILE));
    if (!file)
        return NULL;
    file->mt = mount;
    file->part = volume;
    file->dev = &mount->dev;
    if (mount->ops->fopen && mount->ops->fopen(file, relative + strlen(volume->dir) + 1, mode)) {
        free(file);
        return NULL;
    }
    atomic_inc(&mount->ref);
    return file;
}

FILE *fopen(const char *path, const char *mode)
{
    struct imount *mount = find_mount(path);
    if (!mount)
        return NULL;
    int result = os_mutex_pend(&mount->mutex, 0);
    FILE *opened = NULL;
    if (mount->avaliable) {
        if (result != OS_NO_ERR)
            return NULL;
        opened = open_locked(mount, path, mode);
    }
    os_mutex_post(&mount->mutex);
    return opened;
}

int fget_attrs(FILE *file, struct vfs_attr *attr)
{
    int wait = os_mutex_pend(&file->mt->mutex, 0);
    if (!file->mt->avaliable) {
        os_mutex_post(&file->mt->mutex);
        return NO_DEVICE;
    }
    if (wait != OS_NO_ERR)
        return NO_DEVICE;
    attr->attr = 0;
    int result = file->mt->ops->fget_attrs ? file->mt->ops->fget_attrs(file, attr) : 0;
    os_mutex_post(&file->mt->mutex);
    return result;
}

int fseek(FILE *file, int offset, int orig)
{
    int wait = os_mutex_pend(&file->mt->mutex, 0);
    if (!file->mt->avaliable) {
        os_mutex_post(&file->mt->mutex);
        return NO_DEVICE;
    }
    if (wait != OS_NO_ERR)
        return NO_DEVICE;
    int result = file->mt->ops->fseek ? file->mt->ops->fseek(file, offset, orig) : 0;
    os_mutex_post(&file->mt->mutex);
    return result;
}

int fwrite(FILE *file, void *buf, unsigned len)
{
    int result = 0;
    int wait = os_mutex_pend(&file->mt->mutex, 0);
    if (file->mt->avaliable) {
        if (wait != OS_NO_ERR)
            return 0;
        if (file->mt->ops->fwrite)
            result = file->mt->ops->fwrite(file, buf, len);
    }
    os_mutex_post(&file->mt->mutex);
    return result;
}

int fclose(FILE *file)
{
    int result = os_mutex_pend(&file->mt->mutex, 0);
    if (!file->mt->avaliable) {
        os_mutex_post(&file->mt->mutex);
        result = INVALID_FILE;
    }
    if (file->mt->ops->fclose)
        file->mt->ops->fclose(file);
    if (!result)
        os_mutex_post(&file->mt->mutex);
    struct imount *mount = file->mt;
    if (atomic_dec_and_test(&mount->ref)) {
        local_irq_disable();
        list_del(&mount->entry);
        local_irq_enable();
        if (mount->ops->unmount)
            mount->ops->unmount(mount);
        free(mount);
    }
    free(file);
    return result;
}
