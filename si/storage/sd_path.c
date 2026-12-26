#include "storage/sdfile.h"
#include "reconstruction/literals.h"
#include "driver/crc.h"
#include "system/heap.h"
#include <string.h>

/* Keep the short calls between name parsing, lookup and opening in
 * one code section while LTO shares the SDFILE address converters. */
#pragma code_seg(".text.sd.path")

enum {
    ABSOLUTE_OFFSET = 16,
    BAD_HEADER = -251,
    BAD_DIRECTORY = -254,
    NOT_FOUND = -255,
};

static void uppercase(char *name, unsigned size)
{
    while (size--) {
        if (*name >= 'a' && *name <= 'z')
            *name -= 'a' - 'A';
        ++name;
    }
}

const char *sd_path_component(const char *path, char *name)
{
    if (*path == '/')
        ++path;
    const char *end = strchr(path, '/');
    int length = end ? end - path : (int)strlen(path);
    int copied = length < SD_NAME_SIZE ? length : SD_NAME_SIZE - 1;
    memcpy(name, path, copied);
    name[copied] = 0;
    uppercase(name, copied);
    path += length;
    return *path == '/' ? path + 1 : path;
}

static int match_name(const char *actual, const char *wanted, uint8_t length)
{
    /* A star skips through the next dot in the name. Both pointers
     * continue advancing, even during the skip. */
    uint8_t star = 0;
    while (length--) {
        if (star) {
            if (*actual == '.')
                star = 0;
        } else if (*actual != *wanted) {
            if (*wanted != '?') {
                if (*wanted != '*')
                    return -1;
                star = 1;
            }
        } else if (!*actual) {
            break;
        }
        ++actual;
        ++wanted;
    }
    return 0;
}

int sd_name_compare(const char *name, const char *pattern)
{
    char actual[SD_NAME_SIZE + 1] = {0}, wanted[SD_NAME_SIZE + 1] = {0};
    memcpy(actual, name, SD_NAME_SIZE);
    memcpy(wanted, pattern, SD_NAME_SIZE);
    uppercase(actual, SD_NAME_SIZE);
    uppercase(wanted, SD_NAME_SIZE);
    return match_name(actual, wanted, SD_NAME_SIZE);
}

uint32_t sd_mapped_address(uint32_t offset)
{
    return offset - sd_image.map.physical + sd_image.map.mapped;
}

static int scan_child(uint32_t start, SdEntry *result, const char *name)
{
    const SdEntry *record = (const SdEntry *)start + 1;
    /* Bad CRCs consume the retry budget. Valid entries may be skipped
     * until the directory terminator regardless of their count. */
    int retries = 32;
    SdEntry entry;
    while (retries > 0) {
        memcpy(&entry, record, sizeof entry);
        if (crc16(&entry.data_crc, sizeof entry - sizeof entry.header_crc) != entry.header_crc) {
            --retries;
            ++record;
            continue;
        }
        if (!sd_name_compare(entry.name, name)) {
            memcpy(result, &entry, sizeof entry);
            return 0;
        }
        ++record;
        if (entry.last)
            return 1;
    }
    return BAD_DIRECTORY;
}

static int find_child(SdFile *file, const SdFile *parent, const char *name)
{
    int result = scan_child(parent->entry.start, &file->entry, name);
    if (result)
        return result;
    if (file->entry.flags & ABSOLUTE_OFFSET)
        file->entry.start = sd_mapped_address(file->entry.start);
    else
        file->entry.start += parent->entry.start;
    return 0;
}

static int find_resource(SdEntry *result, const char *name)
{
    const SdEntry *record = sd_image.resources;
    for (;;) {
        SdEntry entry;
        memcpy(&entry, record, sizeof entry);
        if (crc16(&entry.data_crc, sizeof entry - sizeof entry.header_crc) != entry.header_crc)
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

static int open_application(SdFile *file, const char *path)
{
    char name[SD_NAME_SIZE + 1] = {0};
    SdFile root;
    memcpy(&root.entry, sd_image.app, sizeof root.entry);
    root.entry.start = sd_image.map.mapped;
    sd_path_component(path, name);
    return find_child(file, &root, name);
}

static int open_resource(SdFile *file, const char *path)
{
    SdFile folder;
    char name[SD_NAME_SIZE + 1] = {0};
    const char *child = sd_path_component(path, name);
    if (*child) {
        int result = find_resource(&folder.entry, name);
        if (result)
            return result;
        if ((folder.entry.flags & SD_TYPE_MASK) != SD_DIRECTORY)
            return NOT_FOUND;
        sd_path_component(child, name);
        return find_child(file, &folder, name);
    }
    int result = find_resource(&file->entry, name);
    if (!result) {
        file->entry.start += sizeof(SdEntry);
        file->entry.size -= sizeof(SdEntry);
    }
    return result;
}

int sd_open(StorageFile *file, const char *path, const char *mode)
{
    (void)mode;
    if (!path)
        return BAD_DIRECTORY;
    SdFile *state = malloc(sizeof *state);
    if (!state)
        return 0;
    memset(state, 0, sizeof *state);
    const char *volume = file->volume->name;
    int result;
    if (!strcmp(volume, literals.app_volume)) {
        result = open_application(state, path);
    } else if (!strcmp(volume, literals.res_volume)) {
        result = open_resource(state, path);
    } else {
        /* An unknown volume leaves the handle empty and returns zero. */
        result = 0;
        goto failed;
    }
    if (!result) {
        file->context = state;
        return 0;
    }
failed:
    free(state);
    return result;
}
