#include "storage/router.h"
#include <stdbool.h>
#include <string.h>
#include "driver/crc.h"
#include "storage/backend.h"
#include "system/boot.h"

int records_start(void)
{
    for (const RecordBackend *store = stores; store < stores + STORE_COUNT; store++)
        if (store->start)
            store->start();
    return 0;
}

static const RecordBackend *first_store(RecordKey key)
{
    for (const RecordBackend *store = stores; store < stores + STORE_COUNT; store++)
        if (store->accept && store->accept(key) == 1)
            return store;
    return NULL;
}

static int read_from(const RecordBackend *store, RecordKey key, void *data, unsigned size)
{
    if (store->accept && store->accept(key) == 1 && store->read)
        return store->read(key, data, size);
    return 0;
}

static bool boot_address(void *data)
{
    unsigned zeros = 0;
    for (unsigned i = 0; i < sizeof boot_info.address.bytes; i++)
        if (!boot_info.address.bytes[i])
            zeros++;
    if (zeros == sizeof boot_info.address.bytes ||
        crc16(boot_info.address.bytes, sizeof boot_info.address.bytes) !=
            __builtin_bswap16(boot_info.address.crc))
        return false;
    memcpy(data, boot_info.address.bytes, sizeof boot_info.address.bytes);
    return true;
}

int records_read(RecordKey key, void *data, unsigned size)
{
    if (key == RECORD_ADDRESS) {
        if (size < sizeof boot_info.address.bytes)
            return 0;
        if (boot_address(data))
            return sizeof boot_info.address.bytes;
    }
    if (key >= 1 && key <= 99)
        return read_from(&stores[STORE_VM], key, data, size);

    /* Other records try their preferred store before the read-only
     * configuration file. The file may itself be the preferred store. */
    if (key < RECORD_FILE_FIRST || key > RECORD_FILE_LAST) {
        const RecordBackend *store = first_store(key);
        if (store) {
            int length = read_from(store, key, data, size);
            if (length > 0)
                return length;
        }
    }
    return read_from(&stores[STORE_FILE], key, data, size);
}

int records_write(RecordKey key, const void *data, unsigned size)
{
    const RecordBackend *store;
    if (key >= 1 && key <= 99)
        store = &stores[STORE_VM];
    else if (key >= RECORD_FILE_FIRST && key <= RECORD_FILE_LAST)
        store = &stores[STORE_FILE];
    else
        store = first_store(key);
    return store && store->write ? store->write(key, data, size) : 0;
}
