#include "storage/sdfile.h"
#include "driver/flash.h"
#include "kernel/heap.h"
#include "kernel/init.h"
#include "storage/sd_mount.h"
#include "storage/sd_path.h"
#include <string.h>

enum { INVALID_WRITE = -250 };

SdImage sd_image;
const char sdfile_name[] = "sdfile";

uint32_t file_flash_offset(const void *address)
{
    return (uintptr_t)address - sd_image.map.mapped + sd_image.map.physical;
}

static int sd_mount(Mount *mount, unsigned options)
{
    (void)options;
    Volume *app = &mount->first;
    Volume *res = heap_zero(sizeof *res);
    if (res)
        app->next = res;
    app->offset = (uintptr_t)sd_image.app;
    app->name[0] = 'a';
    app->name[1] = 'p';
    app->name[2] = 'p';
    app->name[3] = '\0';
    res->offset = (uintptr_t)sd_image.resources;
    res->name[0] = 'r';
    res->name[1] = 'e';
    res->name[2] = 's';
    res->name[3] = '\0';
    mount->volume_count = 2;
    return 0;
}

static int sd_read(StorageFile *file, void *data, unsigned length)
{
    if (!file || !file->context)
        return 0;
    SdFile *state = file->context;
    /* SI copies the requested count before limiting the reported length. */
    unsigned position = state->position;
    unsigned size = state->entry.size;
    memcpy(data, (const void *)(state->entry.start + position), length);
    unsigned left = size - position;
    if (length > left)
        length = left;
    state->position += length;
    return length;
}

static int sd_write(StorageFile *file, const void *data, unsigned length)
{
    if (!file || !file->context)
        return 0;
    SdFile *state = file->context;
    unsigned left = state->entry.size - state->position;
    if (length > left)
        length = left;
    uint32_t offset = file_flash_offset((void *)(state->entry.start + state->position));
    unsigned unit = boot_state()->vm.alignment == 1 ? FLASH_PAGE_BYTES : FLASH_SECTOR_BYTES;
    /* Validate the entire write before programming any page. Setting
     * a flash bit back to one would require an erase. */
    unsigned remaining = length;
    uint32_t at = offset;
    unsigned size = 0;
    do {
        const uint8_t *input = (const uint8_t *)((uintptr_t)data + (at - offset));
        remaining -= size;
        size = remaining < unit ? remaining : unit;
        const uint8_t *stored = (const uint8_t *)sd_mapped_address(at);
        unsigned i;
        for (i = 0; i < size; ++i)
            if ((stored[i] | input[i]) != stored[i])
                break;
        if (i != size)
            goto incompatible;
        at += size;
    } while (at < offset + length);
    int written = flash_write_at(data, length, offset);
    if (written == (int)length)
        state->position += length;
    return written;
incompatible:
    return INVALID_WRITE;
}

static int sd_seek(StorageFile *file, int offset, int origin)
{
    if (file && file->context) {
        SdFile *state = file->context;
        switch (origin) {
            case 0:
                state->position = offset;
                break;
            case 1:
                state->position += offset;
                break;
            case 2:
                state->position = state->entry.size - offset;
                break;
        }
    }
    return 0;
}

static unsigned sd_length(StorageFile *file)
{
    SdFile *state = file ? file->context : NULL;
    return state ? state->entry.size : 0;
}

static unsigned sd_tell(StorageFile *file)
{
    SdFile *state = file ? file->context : NULL;
    return state ? state->position : 0;
}

static int sd_get_name(StorageFile *file, char *name, int length)
{
    if (!file || !file->context)
        return 0;
    SdFile *state = file->context;
    if (length > SD_NAME_SIZE)
        length = SD_NAME_SIZE;
    memcpy(name, state->entry.name, length);
    return length;
}

static int sd_close(StorageFile *file)
{
    if (file)
        free(file->context);
    return 0;
}

static int sd_attributes(StorageFile *file, FileAttributes *attributes)
{
    if (file && file->context) {
        SdFile *state = file->context;
        if ((state->entry.flags & SD_TYPE_MASK) == SD_DIRECTORY)
            attributes->flags |= 4;
        attributes->size = state->entry.size;
        attributes->start = (const uint8_t *)state->entry.start;
    }
    return 0;
}

early_initcall(sd_start);

const FileSystem sdfile_ops __attribute__((section(".vfs_operations"))) = {
    .name = sdfile_name,
    .mount = sd_mount,
    .open = sd_open,
    .read = sd_read,
    .write = sd_write,
    .seek = sd_seek,
    .length = sd_length,
    .tell = sd_tell,
    .get_name = sd_get_name,
    .close = sd_close,
    .attributes = sd_attributes,
};
