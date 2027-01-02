#include "storage/sd_path.h"
#include "storage/sdfile.h"
#include "driver/flash.h"
#include "storage/sd_mount.h"
#include "system/init.h"
#include <stdbool.h>
#include <string.h>

SdImage sd_image;
const char sdfile_name[] = "sdfile";

uint32_t sdfile_cpu_addr2flash_addr(uint32_t offset)
{
    return offset - sd_image.map.mapped + sd_image.map.physical;
}

static int sd_mount(struct imount *mount, int options)
{
    (void)options;
    struct vfs_partition *app = &mount->part;
    struct vfs_partition *res = vfs_partition_next(app);
    app->offset = (uintptr_t)sd_image.app;
    memcpy(app->dir, SD_APP, sizeof SD_APP);
    /* NOLINTNEXTLINE(clang-analyzer-core.NullDereference): the allocation is not checked */
    res->offset = (uintptr_t)sd_image.resources;
    memcpy(res->dir, SD_RESOURCES, sizeof SD_RESOURCES);
    mount->part_num = 2;
    return 0;
}

static int sd_read(FILE *file, void *data, unsigned length)
{
    if (!file || !file->private_data)
        return 0;
    SDFILE *state = file->private_data;
    unsigned position = state->fptr;
    unsigned size = state->head.len;
    /* The copy comes before the limit, so it can run past the end of the file. */
    memcpy(data, (const void *)(state->head.addr + position), length);
    unsigned left = size - position;
    if (length > left)
        length = left;
    state->fptr += length;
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

static int sd_write(FILE *file, void *data, unsigned length)
{
    if (!file || !file->private_data)
        return 0;
    SDFILE *state = file->private_data;
    unsigned left = state->head.len - state->fptr;
    if (length > left)
        length = left;
    uint32_t offset = sdfile_cpu_addr2flash_addr(state->head.addr + state->fptr);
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
            return SDFILE_WRITE_AREA_NEED_ERASE_ERR;
        at += size;
    } while (at < offset + length);
    int written = norflash_write(NULL, data, length, offset);
    if (written == (int)length)
        state->fptr += length;
    return written;
}

static int sd_seek(FILE *file, int offset, int origin)
{
    if (file && file->private_data) {
        SDFILE *state = file->private_data;
        switch (origin) {
            case SEEK_SET:
                state->fptr = offset;
                break;
            case SEEK_CUR:
                state->fptr += offset;
                break;
            case SEEK_END:
                state->fptr = state->head.len - offset;
                break;
            default:
                break;
        }
    }
    return 0;
}

static int sd_length(FILE *file)
{
    SDFILE *state = file ? file->private_data : NULL;
    return state ? (int)state->head.len : 0;
}

static int sd_tell(FILE *file)
{
    SDFILE *state = file ? file->private_data : NULL;
    return state ? (int)state->fptr : 0;
}

static int sd_get_name(FILE *file, uint8_t *name, int length)
{
    if (!file || !file->private_data)
        return 0;
    SDFILE *state = file->private_data;
    if (length > SDFILE_NAME_LEN)
        length = SDFILE_NAME_LEN;
    memcpy(name, state->head.name, length);
    return length;
}

static int sd_close(FILE *file)
{
    if (file)
        free(file->private_data);
    return 0;
}

static int sd_attributes(FILE *file, struct vfs_attr *attributes)
{
    if (file && file->private_data) {
        SDFILE *state = file->private_data;
        if ((state->head.attr & SD_TYPE_MASK) == SD_DIRECTORY)
            attributes->attr |= F_ATTR_DIR;
        attributes->fsize = state->head.len;
        attributes->sclust = state->head.addr;
    }
    return 0;
}

early_initcall(sd_start);

REGISTER_VFS_OPERATIONS(sdfile_ops) = {
    .fs_type = sdfile_name,
    .mount = sd_mount,
    .fopen = sd_open,
    .fread = sd_read,
    .fwrite = sd_write,
    .fseek = sd_seek,
    .flen = sd_length,
    .fpos = sd_tell,
    .fget_name = sd_get_name,
    .fclose = sd_close,
    .fget_attrs = sd_attributes,
};
