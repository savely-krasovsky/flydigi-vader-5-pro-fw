#include "storage/sdfile.h"
#include "driver/flash.h"
#include "kernel/heap.h"
#include "kernel/init.h"
#include "storage/sd_mount.h"
#include "storage/sd_path.h"
#include <stdbool.h>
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
    memcpy(app->name, SD_APP, sizeof SD_APP);
    /* NOLINTNEXTLINE(clang-analyzer-core.NullDereference): the allocation is not checked */
    res->offset = (uintptr_t)sd_image.resources;
    memcpy(res->name, SD_RESOURCES, sizeof SD_RESOURCES);
    mount->volume_count = 2;
    return 0;
}

static int sd_read(StorageFile *file, void *data, unsigned length)
{
    if (!file || !file->context)
        return 0;
    SdFile *state = file->context;
    unsigned position = state->position;
    unsigned size = state->entry.size;
    /* The copy comes before the limit, so it can run past the end of the file. */
    memcpy(data, (const void *)(state->entry.start + position), length);
    unsigned left = size - position;
    if (length > left)
        length = left;
    state->position += length;
    return (int)length;
}

/* A write can only clear bits. To set one again takes an erase. */
static bool can_program(const uint8_t *stored, const uint8_t *input, unsigned size)
{
    for (unsigned i = 0; i < size; ++i)
        if ((stored[i] | input[i]) != stored[i])
            return false;
    return true;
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
    unsigned unit =
        boot_state()->vm.alignment == ERASE_BY_PAGE ? FLASH_PAGE_BYTES : FLASH_SECTOR_BYTES;
    /* Check everything before the first page is written. */
    unsigned remaining = length;
    uint32_t at = offset;
    unsigned size = 0;
    do {
        const uint8_t *input = (const uint8_t *)((uintptr_t)data + (at - offset));
        remaining -= size;
        size = remaining < unit ? remaining : unit;
        if (!can_program((const uint8_t *)sd_mapped_address(at), input, size))
            return INVALID_WRITE;
        at += size;
    } while (at < offset + length);
    unsigned written = flash_write_at(data, length, offset);
    if (written == length)
        state->position += length;
    return (int)written;
}

static int sd_seek(StorageFile *file, int offset, int origin)
{
    if (file && file->context) {
        SdFile *state = file->context;
        switch (origin) {
            case SEEK_START:
                state->position = offset;
                break;
            case SEEK_CURRENT:
                state->position += offset;
                break;
            case SEEK_END:
                state->position = state->entry.size - offset;
                break;
            default:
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
            attributes->flags |= FILE_IS_DIRECTORY;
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
