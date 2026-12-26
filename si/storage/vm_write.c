#include "storage/vm_write.h"
#include "driver/crc.h"
#include "driver/flash.h"
#include "reconstruction/ram.h"
#include "storage/header.h"
#include "system/heap.h"
#include <string.h>

static void prepare_write(VmState *vm)
{
    vm_enter();
    VmBank *spare = &vm->banks[!vm->active];
    if (spare->pending)
        vm_erase_bank(spare);
    vm_leave();

    if (vm->open) {
        vm_enter();
        if (vm_needs_collection())
            vm_collect();
        vm_leave();
    }
}

static bool unchanged(RecordKey key, const void *data, unsigned size)
{
    void *previous = malloc(size);
    if (!previous)
        return false;
    /* A read can truncate an existing record. An identical prefix is
     * therefore sufficient to suppress an otherwise shorter write. */
    int length = vm_read(key, previous, size);
    bool same = (int)size == length && !memcmp(previous, data, size);
    free(previous);
    return same;
}

static unsigned free_space(VmState *vm)
{
    VmBank *bank = &vm->banks[vm->active];
    return bank->start + bank->size - vm->next;
}

static int vm_append(RecordKey key, const void *data, unsigned size, bool dma)
{
    VmState *vm = &controller.vm;
    if (!vm->open)
        return VM_CLOSED;
    if (key >= VM_KEYS)
        return VM_BAD_KEY;
    if (size > 0xfff)
        return VM_TOO_LONG;

    prepare_write(vm);
    if (unchanged(key, data, size))
        return size;

    vm_enter();
    unsigned length = sizeof(RecordHeader) + size;
    if (length > free_space(vm))
        vm_collect();
    RecordHeader header = {.crc = crc16(data, size), .key = key, .length = size};
    if (vm->next <= vm->banks[vm->active].start)
        flash_reset();
    VmBank *bank = &vm->banks[vm->active];
    if (vm->next - bank->start >= bank->size)
        flash_reset();
    int result = VM_NO_SPACE;
    if (length <= free_space(vm)) {
        flash_write(&header, vm->next, sizeof header);
        if (size)
            flash_program(data, size, vm->next + sizeof header, dma);
        vm->offsets[key] = vm->next - vm->banks[vm->active].start;
        vm->next += length;
        result = size;
    }
    vm_leave();
    return result;
}

int vm_write(RecordKey key, const void *data, unsigned size)
{
    return vm_append(key, data, size, false);
}

int vm_write_dma(RecordKey key, const void *data, unsigned size)
{
    return vm_append(key, data, size, true);
}
