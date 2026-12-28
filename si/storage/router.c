#include "storage/router.h"
#include "driver/boot.h"
#include "driver/crc.h"
#include "kernel/init.h"
#include "storage/backend.h"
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
    const BootAddress *address = &boot_state()->address;
    uint8_t zeros = 0;
    for (uint8_t i = 0; i < sizeof address->bytes; i++)
        if (!address->bytes[i])
            zeros++;
    if (zeros == sizeof address->bytes ||
        crc16(address->bytes, sizeof address->bytes) != __builtin_bswap16(address->crc))
        return false;
    memcpy(data, address->bytes, sizeof address->bytes);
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
        if (size < BOOT_ADDRESS_BYTES)
            return 0;
        if (boot_address(data))
            return BOOT_ADDRESS_BYTES;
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
