#include "storage/config.h"
#include "driver/crc.h"
#include "storage/address.h"
#include "storage/file.h"
#include "storage/header.h"
#include <string.h>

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
    FileAttributes info = {.flags = 0};
    if (!record_file_attributes(config_path, &info))
        return NO_FILE;
    config_regions.defaults.present = 1;
    config_regions.defaults.data = info.start + sizeof(uint32_t);
    config_regions.defaults.length = info.size - sizeof(uint32_t);

    config_regions.overrides.present = 0;
    if (!record_file_attributes(address_path, &info))
        return NO_FILE;
    config_regions.overrides.data = info.start + OVERRIDE_OFFSET;
    uint32_t length;
    memcpy(&length, config_regions.overrides.data, sizeof length);
    if (!length || length > MAX_OVERRIDE)
        return 0;

    /* The first header gates use of the whole override list. */
    const uint8_t *first = config_regions.overrides.data + sizeof length;
    RecordHeader header;
    memcpy(&header, first, sizeof header);
    if (header.length <= MAX_BODY &&
        (uint8_t)crc16(first + sizeof header, header.length) == header.crc) {
        config_regions.overrides.present = 1;
        config_regions.overrides.data = first;
        config_regions.overrides.length = length;
    }
    return 0;
}

static const IndexedRecord *config_index(RecordKey key)
{
    for (unsigned i = 0; i < sizeof indexed_records / sizeof *indexed_records; i++)
        if (indexed_records[i].key == key)
            return &indexed_records[i];
    return NULL;
}

static int config_scan(const uint8_t *data, unsigned length, ConfigRecord *record)
{
    const uint8_t *end = data + length;
    do {
        RecordHeader header;
        memcpy(&header, data, sizeof header);
        data += sizeof header;
        if (header.length > MAX_BODY)
            return BAD_LENGTH;
        if (header.key == record->key) {
            if ((uint8_t)crc16(data, header.length) != header.crc)
                return BAD_CRC;
            record->length = header.length;
            record->data = data;
            return 0;
        }
        data += header.length;
    } while (data < end);
    return NOT_FOUND;
}

static int config_find(ConfigRecord *record)
{
    if (config_regions.overrides.present == 1 &&
        !config_scan(config_regions.overrides.data, config_regions.overrides.length, record))
        return 0;
    return config_scan(config_regions.defaults.data, config_regions.defaults.length, record);
}

int config_read_index(RecordKey key, void *data, unsigned size, unsigned index)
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
    const uint8_t *item = record.data + index * (format->width + 1);
    if (!*item)
        return NOT_FOUND;
    memcpy(data, item + 1, format->width);
    return format->width;
}

int config_read(RecordKey key, void *data, unsigned size)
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
