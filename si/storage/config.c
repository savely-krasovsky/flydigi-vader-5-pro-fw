#include "storage/config.h"
#include "storage/backend.h"
#include "reconstruction/catalog.h"
#include "driver/crc.h"
#include "storage/address.h"
#include "storage/file.h"
#include "storage/header.h"
#include <string.h>

const char config_path[] = "mnt/sdfile/app/cfg_tool.bin";

enum {
    MAX_BODY = 800,
    OVERRIDE_OFFSET = 512,
    MAX_OVERRIDE = 2048,
    BAD_LENGTH = -249,
    BAD_INDEX = -250,
    NOT_FOUND = -251,
    BAD_CRC = -253,
    TOO_SMALL = -254,
    NO_FILE = -256
};

typedef struct {
    RecordKey key;
    uint16_t length;
    const uint8_t *data;
} ConfigRecord;

_Static_assert(sizeof(ConfigRecord) == 8 && offsetof(ConfigRecord, data) == 4,
               "configuration lookup");

ConfigFiles config_regions;
const IndexedRecord indexed_records[] = {{RECORD_BT_NAME, 32, 20}};

int config_start(void)
{
    uint32_t length = 0;
    FileAttributes info = {.flags = 0};
    RecordHeader header;
    StorageFile *file = record_file_open(catalog.config_path);
    if (!file)
        return NO_FILE;
    file_attributes(file, &info);
    config_regions.defaults.present = 1;
    config_regions.defaults.start = (uintptr_t)info.start + sizeof(uint32_t);
    config_regions.defaults.length = info.size - sizeof(uint32_t);
    record_file_close(file);

    config_regions.overrides.present = 0;
    file = record_file_open(catalog.address_path);
    if (!file)
        return NO_FILE;
    file_attributes(file, &info);
    record_file_close(file);
    /* The override list starts after the fixed Bluetooth address slots. */
    uintptr_t base = (uintptr_t)info.start;
    config_regions.overrides.start = base + OVERRIDE_OFFSET;
    memcpy(&length, (const void *)config_regions.overrides.start, sizeof length);
    if (!length || length > MAX_OVERRIDE)
        return 0;

    /* The first header gates use of the whole override list. */
    const uint8_t *first = (const uint8_t *)(base + OVERRIDE_OFFSET + sizeof length);
    memcpy(&header, first, sizeof header);
    if (header.length <= MAX_BODY &&
        (uint8_t)crc16(first + sizeof header, header.length) == header.crc) {
        config_regions.overrides.present = 1;
        config_regions.overrides.start += sizeof length;
        config_regions.overrides.length = length;
    }
    return 0;
}

int config_accept(RecordKey key)
{
    (void)key;
    return 1;
}

static const IndexedRecord *config_index(RecordKey key)
{
    const IndexedRecord *item = indexed_records;
    for (unsigned i = 0; i < sizeof indexed_records / sizeof *indexed_records; i++, item++)
        if (item->key == key)
            return item;
    return NULL;
}

static int config_scan(uintptr_t base, unsigned length, ConfigRecord *record)
{
    const uint8_t *data = (const uint8_t *)base;
    const uint8_t *end = (const uint8_t *)(base + length);
    do {
        RecordHeader header;
        memcpy(&header, data, sizeof header);
        if (header.length > MAX_BODY)
            return BAD_LENGTH;
        if (header.key == record->key) {
            data += sizeof header;
            if ((uint8_t)crc16(data, header.length) != header.crc)
                return BAD_CRC;
            record->length = header.length;
            record->data = data;
            return 0;
        }
        data += sizeof header + header.length;
    } while (data < end);
    return NOT_FOUND;
}

static int config_find(ConfigRecord *record)
{
    int status = NOT_FOUND;
    if (config_regions.overrides.present == 1)
        status =
            config_scan(config_regions.overrides.start, config_regions.overrides.length, record);
    if (status)
        status = config_scan(config_regions.defaults.start, config_regions.defaults.length, record);
    return status;
}

static inline int config_item(ConfigRecord *record, unsigned index)
{
    uint8_t present = 0;
    /* The caller validated the key and index before scanning either file. */
    uintptr_t body = (uintptr_t)record->data;
    const IndexedRecord *format = config_index(record->key);
    uint16_t stride = format->width + sizeof present;
    const uint8_t *item = (const uint8_t *)(body + index * stride);
    memcpy(&present, item, sizeof present);
    if (!present)
        return NOT_FOUND;
    record->length = format->width;
    record->data = item + sizeof present;
    return 0;
}

int config_read_index(RecordKey key, void *data, uint16_t size, uint8_t index)
{
    const IndexedRecord *format = config_index(key);
    if (!format)
        return NOT_FOUND;
    if (index >= format->count)
        return BAD_INDEX;
    if (format->width > size)
        return TOO_SMALL;

    ConfigRecord record;
    record.key = key;
    int status = config_find(&record);
    if (status)
        return status;
    status = config_item(&record, index);
    if (status)
        return status;
    if (record.length > size)
        return TOO_SMALL;
    memcpy(data, record.data, record.length);
    return record.length;
}

int config_read(RecordKey key, void *data, uint16_t size)
{
    if (config_index(key))
        return config_read_index(key, data, size, 0);
    ConfigRecord record;
    record.key = key;
    int status = config_find(&record);
    if (status)
        return status;
    if (record.length > size)
        return TOO_SMALL;
    memcpy(data, record.data, record.length);
    return record.length;
}

REGISTER_SYSCFG(file_store, 0) = {.start = config_start,
                                  .accept = config_accept,
                                  .read = config_read,
                                  .read_index = config_read_index};
