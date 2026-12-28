#include "storage/backend.h"
#include "storage/address.h"
#include "storage/vm.h"

const char address_path[] = "mnt/sdfile/app/btif";
const AddressSlot address_slots[] = {{RECORD_ADDRESS, 6}, {RECORD_OSCILLATOR, 6}, {0, 0}};

const char config_path[] = "mnt/sdfile/app/cfg_tool.bin";

int vm_accept(RecordKey key)
{
    return key >= 1 && key <= 127;
}
