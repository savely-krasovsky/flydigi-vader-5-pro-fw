#include "driver/crc.h"
#include "driver/flash.h"
#include "kernel/interrupt.h"
#include "storage/header.h"
#include "storage/vm.h"
#include "storage/vm_store.h"
#include "storage/vm_write.h"

int vm_accept(RecordKey key)
{
    return key >= 1 && key < VM_KEYS;
}

void vm_enter(void)
{
    interrupt_lock();
    vm_volume.busy = 1;
    interrupt_unlock();
    mutex_lock(&vm_volume.state.lock, UINT32_MAX);
}

void vm_leave(void)
{
    interrupt_lock();
    vm_volume.busy = 0;
    interrupt_unlock();
    mutex_unlock(&vm_volume.state.lock);
}

int vm_read(RecordKey key, void *data, uint16_t size)
{
    VmHeader header;
    VmState *vm = &vm_volume.state;
    if (!vm->open)
        return VM_CLOSED;
    if (key >= VM_KEYS)
        return VM_BAD_KEY;
    if (!size)
        return 0;

    const uint16_t *slot = &vm->offsets[key];
    vm_enter();
    int result = VM_NO_RECORD;
    if (*slot) {
        /* Resolve the active bank and slot again after each flash or
         * CRC operation. The CRC covers the entire stored record even
         * when the caller only requests a prefix. */
        flash_read(header, vm->banks[vm->active].start + *slot, sizeof header);
        uint16_t length = vm_header_length(header);
        if (header[VM_HEADER_CRC] ==
            (uint8_t)crc16(flash_address(vm->banks[vm->active].start + *slot + sizeof header),
                           length)) {
            if (length > size)
                length = size;
            flash_read(data, vm->banks[vm->active].start + *slot + sizeof header, length);
            result = length;
        }
    }
    vm_leave();
    return result;
}
