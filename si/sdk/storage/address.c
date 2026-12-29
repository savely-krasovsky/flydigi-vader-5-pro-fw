#include "storage/address.h"
#include "kernel/heap.h"
#include "driver/boot.h"
#include "driver/crc.h"
#include "driver/flash.h"
#include "kernel/mutex.h"
#include "storage/backend.h"
#include "storage/file.h"
#include "storage/header.h"
#include "system/syscfg_id.h"
#include <stdbool.h>
#include <string.h>

const char address_path[] = "mnt/sdfile/app/btif";
const AddressSlot address_slots[] = {{CFG_BT_MAC_ADDR, 6}, {CFG_BT_FRE_OFFSET, 6}, {0, 0}};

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

static int address_find(AddressRecord *record)
{
    const AddressSlot *slot = address_slots;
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

    /* The place of the slot says which address it is, so the stored key is not
     * checked. */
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
    StorageFile *file = record_file_open(address_path);
    if (!file)
        return NO_FILE;
    FileAttributes info = {.flags = 0};
    file_attributes(file, &info);
    addresses.base = info.start;
    record_file_close(file);

    for (const AddressSlot *slot = address_slots; slot->key; slot++) {
        record.key = slot->key;
        int status = address_lookup(&record);
        if (status == ERASED || !status)
            continue;
        uint32_t offset = file_flash_offset(addresses.base);
        unsigned command = boot_state()->vm.alignment == ERASE_BY_PAGE ? ERASE_PAGE : ERASE_SECTOR;
        flash_control(command, offset);
        if (command == ERASE_PAGE)
            flash_control(command, offset + FLASH_PAGE_BYTES);
    }
    return 0;
}

int address_accept(RecordKey key)
{
    for (const AddressSlot *slot = address_slots; slot->key; slot++)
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
    address_find(record);
    unsigned capacity = record->length;
    size = size < capacity ? size : (uint16_t)capacity;
    unsigned length = sizeof(RecordHeader) + capacity;
    uint8_t *entry = malloc(length);
    if (!entry)
        return NO_MEMORY;
    int result = NO_FILE;
    StorageFile *file = record_file_open(address_path);
    if (file) {
        memset(entry, 0, length);
        /* The check covers the padding of a short address too. */
        uint8_t *body = entry + sizeof(RecordHeader);
        memcpy(body, data, size);
        RecordHeader header = {
            .crc = crc16(body, record->length), .key = record->key, .length = record->length};
        memcpy(entry, &header, sizeof header);

        file_seek(file, (int)record->offset, SEEK_START);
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
