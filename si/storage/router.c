#include "storage/router.h"
#include "driver/crc.h"
#include "storage/backend.h"
#include "system/boot.h"
#include "system/init.h"
#include <stdbool.h>
#include <string.h>

/* The SDK passes an opaque handle to the read helper. It rechecks
 * the key even when the registry search just accepted it. */
static int read_from(const void *backend, RecordKey key, void *data, uint16_t size)
{
    const RecordBackend *store = backend;
    if (store->accept && store->accept(key) == 1 && store->read)
        return store->read(key, data, size);
    return 0;
}

static bool boot_address(void *data)
{
    uint8_t zeros = 0;
    for (uint8_t i = 0; i < sizeof boot_info.address.bytes; i++)
        if (!boot_info.address.bytes[i])
            zeros++;
    if (zeros == sizeof boot_info.address.bytes ||
        crc16(boot_info.address.bytes, sizeof boot_info.address.bytes) !=
            __builtin_bswap16(boot_info.address.crc))
        return false;
    memcpy(data, boot_info.address.bytes, sizeof boot_info.address.bytes);
    return true;
}

static inline bool user_key(RecordKey key)
{
    return key >= RECORD_USER_FIRST && key <= RECORD_USER_LAST;
}

static inline bool vm_only(RecordKey key)
{
    return key >= RECORD_VM_FIRST && key <= RECORD_VM_LAST;
}

static inline bool file_only(RecordKey key)
{
    return key >= RECORD_FILE_FIRST && key <= RECORD_FILE_LAST;
}

int records_read(RecordKey key, void *data, uint16_t size)
{
    int result = 0;
    if (key == RECORD_ADDRESS) {
        if (size < sizeof boot_info.address.bytes)
            return 0;
        if (boot_address(data))
            return sizeof boot_info.address.bytes;
    }
    const RecordBackend *store;
    if (user_key(key) || vm_only(key))
        store = &vm_store;
    else if (file_only(key))
        store = &file_store;
    else {
        for (store = stores; store < stores_end; store++) {
            if (!store->accept || store->accept(key) != 1)
                continue;
            result = read_from(store, key, data, size);
            if (result > 0)
                return result;
            break;
        }
        /* A failed lookup retries the file, even if that same backend
         * was the first one to accept the key. */
        store = &file_store;
    }
    return read_from(store, key, data, size);
}

int records_write(RecordKey key, const void *data, uint16_t size)
{
    int result = 0;
    const RecordBackend *store;
    if (user_key(key) || vm_only(key))
        store = &vm_store;
    else if (file_only(key))
        store = &file_store;
    else {
        for (store = stores; store < stores_end; store++)
            if (store->accept && store->accept(key) == 1)
                break;
        if (store >= stores_end)
            return 0;
    }
    if (store->write)
        result = store->write(key, data, size);
    return result;
}

int records_start(void)
{
    for (const RecordBackend *store = stores; store < stores_end; store++)
        if (store->start)
            store->start();
    return 0;
}

platform_initcall(records_start);
