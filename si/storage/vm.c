#include "storage/vm.h"
#include "driver/crc.h"
#include "driver/flash.h"
#include "kernel/interrupt.h"
#include "storage/header.h"
#include "storage/vm_store.h"
#include "storage/vm_write.h"
#include <string.h>

VmStore vm_volume;

enum { MAX_PARTITION = 16384, MIN_SECTORS = 8192, COLLECT_PERCENT = 80 };

static bool vm_erased(uint32_t offset, unsigned size)
{
    const uint8_t *bytes = flash_address(offset);
    while (size--)
        if (*bytes++ != 0xff)
            return false;
    return true;
}

static void recover_current(VmState *vm, uint32_t second, uint32_t *marker)
{
    if (second == VM_COPIED) {
        *marker = vm->active;
        flash_write(marker, vm->banks[1].start, sizeof *marker);
        vm->active = 1;
    } else {
        vm->active = 0;
    }
}

static void select_bank(VmState *vm)
{
    /* Interrupted erasure writes the previous active bit as a full
     * word before switching to the bank marked as copied. */
    uint32_t marker;
    uint32_t first, second;
    flash_read(&first, vm->banks[0].start, sizeof first);
    flash_read(&second, vm->banks[1].start, sizeof second);
    switch (first) {
        case VM_CURRENT:
            recover_current(vm, second, &marker);
            break;
        case VM_COPIED:
            marker = vm->active;
            flash_write(&marker, vm->banks[0].start, sizeof marker);
            vm->active = 0;
            break;
        case 0:
        case UINT32_MAX:
        case VM_COPYING:
            if (second == VM_CURRENT)
                vm->active = 1;
            else
                vm_format();
            break;
        default:
            vm_format();
    }
}

static void rebuild_index(VmState *vm)
{
    VmHeader header;
    const VmBank *bank = &vm->banks[vm->active];
    uint32_t start = bank->start;
    uint32_t offset = start + sizeof(uint32_t);
    /* The loop compares the next body address with this limit. */
    uint32_t end = offset + bank->size;
    do {
        flash_read(header, offset, sizeof header);
        unsigned size = vm_header_length(header);
        RecordKey key = vm_header_key(header);
        uint8_t crc = header[VM_HEADER_CRC];
        uint32_t body = offset + sizeof header;
        if (crc != (uint8_t)crc16(flash_address(body), size))
            break;
        /* Later records replace earlier occurrences of the same key. */
        vm->offsets[key] = offset - start;
        offset = body + size;
    } while (offset + sizeof header < end);
    vm->next = offset;
    bank = &vm->banks[vm->active];
    if (!vm_erased(offset, bank->start + bank->size - offset))
        vm_collect();
    if (vm_needs_collection())
        vm_collect();
}

static bool bank_erased(const VmBank *bank)
{
    return vm_erased(bank->start, bank->size);
}

static int open_vm(uint32_t start, unsigned size, bool small_pages)
{
    VmState *vm = &vm_volume.state;
    if (vm->open) {
        flash_reset();
        return 0;
    }
    vm->small_pages = small_pages;
    if (size >= MIN_SECTORS)
        vm->small_pages = 0;
    memset(vm->offsets, 0, sizeof vm->offsets);
    unsigned bank_size = size / 2;
    vm->banks[0].size = bank_size;
    vm->banks[0].start = start;
    vm->banks[1].size = bank_size;
    vm->banks[1].start = start + bank_size;
    vm->threshold = COLLECT_PERCENT;
    select_bank(vm);
    if (!bank_erased(&vm->banks[!vm->active]))
        vm_erase_bank(&vm->banks[!vm->active]);
    rebuild_index(vm);
    mutex_create(&vm->lock);
    vm->open = 1;
    return 0;
}

static VmPartition read_partition(void)
{
    VmPartition partition = {.alignment = 0};
    flash_control(FLASH_PARTITION, (uintptr_t)&partition);
    return partition;
}

int vm_start(void)
{
    VmPartition partition = read_partition();
    unsigned size = partition.size;
    if (size > MAX_PARTITION)
        size = MAX_PARTITION;
    return open_vm(partition.start, size, partition.alignment == 1);
}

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
