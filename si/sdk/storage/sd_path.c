#include "storage/sd_path.h"
#include "driver/cpu/br23/asm/crc16.h"
#include "storage/sdfile.h"
#include <stdbool.h>
#include <string.h>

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
    int length = end ? (int)(end - path) : (int)strlen(path);
    int copied = length < SDFILE_NAME_LEN ? length : SDFILE_NAME_LEN - 1;
    memcpy(name, path, copied);
    name[copied] = 0;
    uppercase(name, copied);
    path += length;
    return *path == '/' ? path + 1 : path;
}

static int match_name(const char *actual, const char *wanted, uint8_t length)
{
    /* A star skips up to the next dot in the name. The pattern moves on with the
     * name even then. */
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
    char actual[SDFILE_NAME_LEN + 1] = {0}, wanted[SDFILE_NAME_LEN + 1] = {0};
    memcpy(actual, name, SDFILE_NAME_LEN);
    memcpy(wanted, pattern, SDFILE_NAME_LEN);
    uppercase(actual, SDFILE_NAME_LEN);
    uppercase(wanted, SDFILE_NAME_LEN);
    return match_name(actual, wanted, SDFILE_NAME_LEN);
}

uint32_t sd_mapped_address(uint32_t offset)
{
    return offset - sd_image.map.physical + sd_image.map.mapped;
}

enum { MAX_BAD_ENTRIES = 32 };

static int scan_child(uint32_t start, struct sdfile_file_head *result, const char *name)
{
    const struct sdfile_file_head *record = (const struct sdfile_file_head *)start + 1;
    /* Only entries with a bad CRC count. */
    int retries = MAX_BAD_ENTRIES;
    struct sdfile_file_head entry;
    while (retries > 0) {
        memcpy(&entry, record, sizeof entry);
        if (CRC16(&entry.data_crc, sizeof entry - sizeof entry.head_crc) != entry.head_crc) {
            --retries;
            ++record;
            continue;
        }
        if (!sd_name_compare(entry.name, name)) {
            memcpy(result, &entry, sizeof entry);
            return 0;
        }
        ++record;
        if (entry.index)
            return 1;
    }
    return SDFILE_FILE_NOT_EXIST;
}

static int find_child(SDFILE *file, const SDFILE *parent, const char *name)
{
    int result = scan_child(parent->head.addr, &file->head, name);
    if (result)
        return result;
    if (file->head.attr & SD_ABSOLUTE)
        file->head.addr = sd_mapped_address(file->head.addr);
    else
        file->head.addr += parent->head.addr;
    return 0;
}

static int find_resource(struct sdfile_file_head *result, const char *name)
{
    const struct sdfile_file_head *record = sd_image.resources;
    for (;;) {
        struct sdfile_file_head entry;
        memcpy(&entry, record, sizeof entry);
        if (CRC16(&entry.data_crc, sizeof entry - sizeof entry.head_crc) != entry.head_crc)
            return SDFILE_DATA_CRC_ERR;
        if (!sd_name_compare(entry.name, name)) {
            memcpy(result, &entry, sizeof entry);
            result->addr = (uintptr_t)record;
            return 0;
        }
        record = (const struct sdfile_file_head *)((uintptr_t)record + entry.len);
        if (entry.index)
            return SDFILE_DIR_NOT_EXIST;
    }
}

static int open_application(SDFILE *file, const char *path)
{
    char name[SDFILE_NAME_LEN + 1] = {0};
    SDFILE root;
    memcpy(&root.head, sd_image.app, sizeof root.head);
    root.head.addr = sd_image.map.mapped;
    sd_path_component(path, name);
    return find_child(file, &root, name);
}

static int open_resource(SDFILE *file, const char *path)
{
    SDFILE folder;
    char name[SDFILE_NAME_LEN + 1] = {0};
    const char *child = sd_path_component(path, name);
    if (*child) {
        int result = find_resource(&folder.head, name);
        if (result)
            return result;
        if ((folder.head.attr & SD_TYPE_MASK) != SD_DIRECTORY)
            return SDFILE_DIR_NOT_EXIST;
        sd_path_component(child, name);
        return find_child(file, &folder, name);
    }
    int result = find_resource(&file->head, name);
    if (!result) {
        file->head.addr += sizeof(struct sdfile_file_head);
        file->head.len -= sizeof(struct sdfile_file_head);
    }
    return result;
}

int sd_open(FILE *file, const char *path, const char *mode)
{
    (void)mode;
    if (!path)
        return SDFILE_FILE_NOT_EXIST;
    SDFILE *state = malloc(sizeof *state);
    if (!state)
        return 0;
    memset(state, 0, sizeof *state);
    /* An unknown volume gives a file without a context, which reads nothing. */
    const char *volume = file->part->dir;
    int result = 0;
    bool known = true;
    if (!strcmp(volume, SD_APP))
        result = open_application(state, path);
    else if (!strcmp(volume, SD_RESOURCES))
        result = open_resource(state, path);
    else
        known = false;
    if (known && !result)
        file->private_data = state;
    else
        free(state);
    return result;
}
