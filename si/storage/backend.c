#include "storage/backend.h"
#include "storage/address.h"
#include "storage/config.h"
#include "storage/vm.h"

const RecordBackend stores[STORE_COUNT] = {
    [STORE_ADDRESS] = {address_start, address_accept, address_read, address_write, NULL, NULL},
    [STORE_VM] = {vm_start, vm_accept, vm_read, vm_write, vm_write_dma, NULL},
    [STORE_FILE] = {config_start, config_accept, config_read, NULL, NULL, config_read_index}};

const char address_path[] = "mnt/sdfile/app/btif";
const AddressSlot address_slots[] = {{RECORD_ADDRESS, 6}, {RECORD_SECOND_ADDRESS, 6}, {0, 0}};

const char config_path[] = "mnt/sdfile/app/cfg_tool.bin";

int vm_accept(RecordKey key)
{
    return key >= 1 && key <= 127;
}

int config_accept(RecordKey key)
{
    (void)key;
    return 1;
}
