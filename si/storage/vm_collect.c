#include "driver/flash.h"
#include "storage/header.h"
#include "storage/vm_store.h"
#include "storage/vm_write.h"

static void copy_record(uint32_t to, uint32_t from, unsigned length)
{
    /* The BR23 implementation keeps one page on the task stack.
     * Re-read the header along with the body on the first transfer. */
    uint8_t buffer[FLASH_PAGE_BYTES];
    for (;;) {
        unsigned chunk = length;
        if (chunk > sizeof buffer)
            chunk = sizeof buffer;
        if (!chunk)
            return;
        flash_read(buffer, from, chunk);
        flash_write(buffer, to, chunk);
        length -= chunk;
        to += chunk;
        from += chunk;
    }
}

void vm_collect(void)
{
    VmState *vm = &vm_volume.state;
    VmHeader header;
    VmBank *spare = &vm->banks[!vm->active];
    if (spare->pending)
        return;

    vm->next = spare->start + sizeof(uint32_t);
    uint32_t marker = VM_COPYING;
    flash_write(&marker, spare->start, sizeof marker);
    for (unsigned key = 0; key < VM_KEYS; key++) {
        if (!vm->offsets[key])
            continue;
        flash_read(header, vm->banks[vm->active].start + vm->offsets[key], sizeof header);
        unsigned body_size = vm_header_length(header);
        spare = &vm->banks[!vm->active];
        if (vm->next + sizeof header + body_size > spare->start + spare->size) {
            vm_format();
            return;
        }
        unsigned length = sizeof header + body_size;
        /* Use the current source and index again after the header read. */
        copy_record(vm->next, vm->banks[vm->active].start + vm->offsets[key], length);
        vm->offsets[key] = vm->next - vm->banks[!vm->active].start;
        vm->next += length;
    }

    /* Finish copying before erasing the source. Recovery uses these
     * markers to tell an interrupted erase from an incomplete copy. */
    marker = VM_COPIED;
    flash_write(&marker, vm->banks[!vm->active].start, sizeof marker);
    vm_erase_bank(&vm->banks[vm->active]);
    vm->active ^= 1;
    marker = VM_CURRENT;
    flash_write(&marker, vm->banks[vm->active].start, sizeof marker);
}

int vm_needs_collection(void)
{
    VmState *vm = &vm_volume.state;
    VmBank *active = &vm->banks[vm->active];
    return vm->next > active->start + active->size * vm->threshold / 100;
}
