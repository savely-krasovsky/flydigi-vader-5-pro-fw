#include "storage/backend.h"

const RecordBackend stores[STORE_COUNT] = {
    [STORE_ADDRESS] = {address_start, address_accept, address_read, address_write, NULL, NULL},
    [STORE_VM] = {vm_start, vm_accept, vm_read, vm_write, vm_rewrite, NULL},
    [STORE_FILE] = {config_start, config_accept, config_read, NULL, NULL, config_read_index}};

int address_accept(RecordKey key)
{
    return key == RECORD_ADDRESS || key == RECORD_SECOND_ADDRESS;
}

int vm_accept(RecordKey key)
{
    return key >= 1 && key <= 127;
}

int config_accept(RecordKey key)
{
    (void)key;
    return 1;
}
