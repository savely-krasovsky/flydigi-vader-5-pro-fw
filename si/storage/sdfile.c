#include "storage/sdfile.h"
#include "reconstruction/literals.h"
#include "driver/crc.h"
#include "driver/flash.h"
#include "system/heap.h"
#include <string.h>

enum {
    NAME_SIZE = 16,
    DIRECTORY = 3,
    TYPE_MASK = 15,
    ABSOLUTE_OFFSET = 16,
    INVALID_WRITE = -250,
    BAD_HEADER = -251,
    BAD_DIRECTORY = -254,
    NOT_FOUND = -255,
};

typedef struct {
    uint32_t position;
    SdEntry entry;
} SdFile;

_Static_assert(sizeof(SdFile) == 36 && offsetof(SdFile, entry) == 4, "SDFILE handle");

SdImage sd_image;
const char sdfile_name[] = "sdfile";

uint32_t file_flash_offset(const void *address)
{
    return (uintptr_t)address - sd_image.map.mapped + sd_image.map.physical;
}

uint32_t sd_mapped_address(uint32_t offset)
{
    return offset - sd_image.map.physical + sd_image.map.mapped;
}

static int sd_mount(Mount *mount, unsigned options)
{
    (void)options;
    Volume *app = &mount->first;
    Volume *res = heap_zero(sizeof *res);
    if (res)
        app->next = res;
    app->offset = (uintptr_t)sd_image.app;
    memcpy(app->name, literals.app_volume, sizeof literals.app_volume);
    res->offset = (uintptr_t)sd_image.resources;
    memcpy(res->name, literals.res_volume, sizeof literals.res_volume);
    mount->volume_count = 2;
    return 0;
}

static void uppercase(char *name, unsigned size)
{
    while (size--) {
        if (*name >= 'a' && *name <= 'z')
            *name -= 'a' - 'A';
        ++name;
    }
}

static const char *next_component(const char *path, char *name)
{
    if (*path == '/')
        ++path;
    const char *end = strchr(path, '/');
    unsigned length = end ? (unsigned)(end - path) : strlen(path);
    unsigned copied = length < NAME_SIZE ? length : NAME_SIZE - 1;
    memcpy(name, path, copied);
    name[copied] = 0;
    uppercase(name, copied);
    path += length;
    return *path == '/' ? path + 1 : path;
}

int sd_name_compare(const char *name, const char *pattern)
{
    char actual[NAME_SIZE + 1] = {0}, wanted[NAME_SIZE + 1] = {0};
    memcpy(actual, name, NAME_SIZE);
    memcpy(wanted, pattern, NAME_SIZE);
    uppercase(actual, NAME_SIZE);
    uppercase(wanted, NAME_SIZE);
    /* A star skips through the next dot in the name. Both indices
     * continue advancing, even during the skip. */
    bool star = false;
    for (unsigned i = 0; i < NAME_SIZE; ++i) {
        if (star) {
            if (actual[i] == '.')
                star = false;
        } else if (actual[i] == wanted[i]) {
            if (!actual[i])
                break;
        } else if (wanted[i] == '*') {
            star = true;
        } else if (wanted[i] != '?') {
            return -1;
        }
    }
    return 0;
}

static bool valid_header(const SdEntry *entry)
{
    return crc16(&entry->data_crc, sizeof *entry - sizeof entry->header_crc) == entry->header_crc;
}

static int find_child(SdFile *file, const SdFile *parent, const char *name)
{
    const SdEntry *record = (const SdEntry *)parent->entry.start + 1;
    unsigned retries = 32;
    while (retries) {
        SdEntry entry;
        memcpy(&entry, record, sizeof entry);
        if (!valid_header(&entry)) {
            --retries;
            ++record;
            continue;
        }
        if (!sd_name_compare(entry.name, name)) {
            memcpy(&file->entry, &entry, sizeof entry);
            if (file->entry.flags & ABSOLUTE_OFFSET)
                file->entry.start = sd_mapped_address(file->entry.start);
            else
                file->entry.start += parent->entry.start;
            return 0;
        }
        ++record;
        if (entry.last)
            return 1;
    }
    return BAD_DIRECTORY;
}

static int find_resource(const char *name, SdEntry *result)
{
    const SdEntry *record = sd_image.resources;
    for (;;) {
        SdEntry entry;
        memcpy(&entry, record, sizeof entry);
        if (!valid_header(&entry))
            return BAD_HEADER;
        if (!sd_name_compare(entry.name, name)) {
            memcpy(result, &entry, sizeof entry);
            result->start = (uintptr_t)record;
            return 0;
        }
        record = (const SdEntry *)((uintptr_t)record + entry.size);
        if (entry.last)
            return NOT_FOUND;
    }
}

static int open_resource(SdFile *file, char *name, const char *child)
{
    if (*child) {
        SdFile folder;
        int result = find_resource(name, &folder.entry);
        if (result)
            return result;
        if ((folder.entry.flags & TYPE_MASK) != DIRECTORY)
            return NOT_FOUND;
        next_component(child, name);
        return find_child(file, &folder, name);
    }
    int result = find_resource(name, &file->entry);
    if (!result) {
        file->entry.start += sizeof(SdEntry);
        file->entry.size -= sizeof(SdEntry);
    }
    return result;
}

static int sd_open(StorageFile *file, const char *path, const char *mode)
{
    (void)mode;
    if (!path)
        return BAD_DIRECTORY;
    SdFile *state = malloc(sizeof *state);
    if (!state)
        return 0;
    memset(state, 0, sizeof *state);
    char name[NAME_SIZE + 1] = {0};
    const char *remaining = next_component(path, name);
    const char *volume = file->volume->name;
    int result;
    if (!strcmp(volume, literals.app_volume)) {
        SdFile root;
        memcpy(&root.entry, sd_image.app, sizeof root.entry);
        root.entry.start = sd_image.map.mapped;
        result = find_child(state, &root, name);
    } else if (!strcmp(volume, literals.res_volume)) {
        result = open_resource(state, name, remaining);
    } else {
        free(state);
        return 0;
    }
    if (result)
        free(state);
    else
        file->context = state;
    return result;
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
    uint32_t offset = file_flash_offset((void *)(state->entry.start + state->position));
    unsigned unit = boot_info.vm.alignment == 1 ? 256 : 4096;
    unsigned left = state->entry.size - state->position;
    if (length > left)
        length = left;
    const uint8_t *input = data;
    unsigned done = 0;
    do {
        unsigned size = length - done < unit ? length - done : unit;
        const uint8_t *stored = (const uint8_t *)sd_mapped_address(offset + done);
        for (unsigned i = 0; i < size; ++i)
            if ((stored[i] | input[done + i]) != stored[i])
                return INVALID_WRITE;
        done += size;
    } while (done < length);
    int written = flash_write_at(data, length, offset);
    if (written == (int)length)
        state->position += length;
    return written;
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
    if (length > NAME_SIZE)
        length = NAME_SIZE;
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
        if ((state->entry.flags & TYPE_MASK) == DIRECTORY)
            attributes->flags |= 4;
        attributes->size = state->entry.size;
        attributes->start = (const uint8_t *)state->entry.start;
    }
    return 0;
}

const FileSystem file_systems[FILE_SYSTEMS] = {{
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
}};
