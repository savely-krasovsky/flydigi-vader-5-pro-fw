#include "storage/backend.h"
#include "storage/address.h"
#include "storage/config.h"
#include "storage/vm.h"

const RecordBackend address_store = {
    .start = address_start, .accept = address_accept, .read = address_read, .write = address_write};
const RecordBackend vm_store = {.start = vm_start,
                                .accept = vm_accept,
                                .read = vm_read,
                                .write = vm_write,
                                .write_dma = vm_write_dma};
const RecordBackend file_store = {.start = config_start,
                                  .accept = config_accept,
                                  .read = config_read,
                                  .read_index = config_read_index};

const char address_path[] = "mnt/sdfile/app/btif";
const AddressSlot address_slots[] = {{RECORD_ADDRESS, 6}, {RECORD_OSCILLATOR, 6}, {0, 0}};

const char config_path[] = "mnt/sdfile/app/cfg_tool.bin";

int vm_accept(RecordKey key)
{
    return key >= 1 && key <= 127;
}
