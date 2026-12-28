#include "storage/address.h"
#include "storage/backend.h"
#include "driver/crc.h"
#include "driver/flash.h"
#include "reconstruction/catalog.h"
#include "storage/file.h"
#include "storage/header.h"
#include "system/boot.h"
#include "system/heap.h"
#include "system/mutex.h"
#include <stdbool.h>
#include <string.h>

const char address_path[] = "mnt/sdfile/app/btif";
const AddressSlot address_slots[] = {{RECORD_ADDRESS, 6}, {RECORD_OSCILLATOR, 6}, {0, 0}};

enum {
    NO_MEMORY = -240,
    TOO_SMALL = -241,
    WRITE_FAILED = -242,
    BAD_RECORD = -243,
    UNKNOWN_SLOT = -245,
    NO_FILE = -246,
    NOT_EMPTY = -247,
    ERASED = -248
};

static struct {
    const uint8_t *base;
    Mutex lock;
} addresses;

typedef struct {
    RecordKey key;
    uint16_t length;
    union {
        unsigned offset;
        const uint8_t *data;
    };
} AddressRecord;

_Static_assert(sizeof(AddressRecord) == 8 && offsetof(AddressRecord, data) == 4, "address lookup");

StorageFile *record_file_open(const char *path)
{
    StorageFile *file = file_open(path, "r");
    return file;
}

void record_file_close(StorageFile *file)
{
    if (file)
        file_close(file);
}

static int address_find(AddressRecord *record)
{
    const AddressSlot *slot = catalog.address_slots;
    unsigned offset = 0;
    for (; slot->key; slot++) {
        if (slot->key == record->key) {
            record->length = slot->length;
            record->offset = offset;
            return 1;
        }
        offset += sizeof(RecordHeader) + slot->length;
    }
    return 0;
}

static int address_lookup(AddressRecord *record)
{
    if (!address_find(record))
        return UNKNOWN_SLOT;
    const uint8_t *entry = addresses.base + record->offset;
    RecordHeader header;
    memcpy(&header, entry, sizeof header);
    uint32_t erased;
    memset(&erased, 0xff, sizeof erased);
    if (!memcmp(&header, &erased, sizeof erased))
        return ERASED;

    /* The slot position identifies the address. Only the stored length
     * and the low byte of the body CRC participate in validation. */
    const uint8_t *data = entry + sizeof header;
    uint16_t length = header.length;
    if (record->length != length || (uint8_t)crc16(data, length) != header.crc)
        return BAD_RECORD;
    record->data = data;
    return 0;
}

int address_start(void)
{
    AddressRecord record;
    mutex_create(&addresses.lock);
    StorageFile *file = record_file_open(catalog.address_path);
    if (!file)
        return NO_FILE;
    FileAttributes info = {.flags = 0};
    file_attributes(file, &info);
    addresses.base = info.start;
    record_file_close(file);

    for (const AddressSlot *slot = catalog.address_slots; slot->key; slot++) {
        record.key = slot->key;
        int status = address_lookup(&record);
        if (status == ERASED || !status)
            continue;
        uint32_t offset = file_flash_offset(addresses.base);
        unsigned command = boot_info.vm.alignment == 1 ? ERASE_PAGE : ERASE_SECTOR;
        flash_control(command, offset);
        if (command == ERASE_PAGE)
            flash_control(command, offset + FLASH_PAGE_BYTES);
    }
    return 0;
}

int address_accept(RecordKey key)
{
    for (const AddressSlot *slot = catalog.address_slots; slot->key; slot++)
        if (slot->key == key)
            return 1;
    return 0;
}

int address_read(RecordKey key, void *data, uint16_t size)
{
    AddressRecord record = {.length = 0};
    record.key = key;
    mutex_lock(&addresses.lock, UINT32_MAX);
    int result = address_lookup(&record);
    if (!result) {
        result = TOO_SMALL;
        if (record.length <= size) {
            memcpy(data, record.data, record.length);
            result = record.length;
        }
    }
    mutex_unlock(&addresses.lock);
    return result;
}

static int write_slot(AddressRecord *record, const void *data, uint16_t size)
{
    RecordHeader wire = {.crc = 0};
    address_find(record);
    unsigned capacity = record->length;
    size = size < capacity ? size : capacity;
    unsigned length = sizeof wire + capacity;
    uint8_t *entry = malloc(length);
    if (!entry)
        return NO_MEMORY;
    int result = NO_FILE;
    StorageFile *file = record_file_open(catalog.address_path);
    if (file) {
        memset(entry, 0, length);
        /* The first copy reserves the header with a zero check byte.
         * The second seals the same key and length over the padded body. */
        const AddressRecord slot = *record;
        RecordHeader header = {.length = slot.length};
        header.key = slot.key;
        wire = header;
        memcpy(entry, &wire, sizeof wire);
        uint8_t *body = entry + sizeof wire;
        memcpy(body, data, size);
        header.crc = crc16(body, header.length);
        wire = header;
        memcpy(entry, &wire, sizeof wire);

        file_seek(file, record->offset, 0);
        result = file_write(file, entry, length) == (int)length ? (int)size : WRITE_FAILED;
    }
    free(entry);
    record_file_close(file);
    return result;
}

int address_write(RecordKey key, const void *data, uint16_t size)
{
    AddressRecord record;
    mutex_lock(&addresses.lock, UINT32_MAX);
    record.key = key;
    if (address_lookup(&record) != ERASED) {
        mutex_unlock(&addresses.lock);
        return NOT_EMPTY;
    }
    int result = write_slot(&record, data, size);
    mutex_unlock(&addresses.lock);
    return result;
}

REGISTER_SYSCFG(address_store, 2) = {
    .start = address_start, .accept = address_accept, .read = address_read, .write = address_write};
