#include "storage/vm_write.h"
#include "kernel/heap.h"
#include "driver/crc.h"
#include "driver/flash.h"
#include "driver/flash_program.h"
#include "storage/backend.h"
#include "storage/header.h"
#include "storage/vm.h"
#include "storage/vm_store.h"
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
        if (vm_needs_collection() == 1)
            vm_collect();
        vm_leave();
    }
}

static bool unchanged(RecordKey key, const void *data, uint16_t size)
{
    void *previous = malloc(size);
    if (!previous)
        return false;
    /* A read can truncate an existing record. An identical prefix is
     * therefore sufficient to suppress an otherwise shorter write. */
    uint16_t length = vm_read(key, previous, size);
    if (length == size && !memcmp(previous, data, size)) {
        free(previous);
        return true;
    }
    free(previous);
    return false;
}

static int vm_append(RecordKey key, const void *data, uint16_t size, uint8_t dma)
{
    VmState *vm = &vm_volume.state;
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
    unsigned length = size + sizeof(VmHeader);
    const VmBank *active = &vm->banks[vm->active];
    if (length > active->start + active->size - vm->next)
        vm_collect();

    VmHeader header = {[VM_HEADER_CRC] = crc16(data, size),
                       [VM_HEADER_KEY_LOW] = key,
                       [VM_HEADER_KEY_LENGTH] = ((key >> 8) & 0xf) | (size << 4),
                       [VM_HEADER_LENGTH_HIGH] = size >> 4};

    /* Collection can change banks. Recheck both limits against the
     * current bank before publishing the new offset. */
    if (vm->next <= vm->banks[vm->active].start)
        flash_reset();
    if (vm->next - vm->banks[vm->active].start >= vm->banks[vm->active].size)
        flash_reset();

    int result = VM_NO_SPACE;
    active = &vm->banks[vm->active];
    if (length <= active->start + active->size - vm->next) {
        flash_write(header, vm->next, sizeof header);
        if (size) {
            uint32_t offset = vm->next + sizeof header;
            if (dma)
                flash_program(data, size, offset, true);
            else
                flash_write(data, offset, size);
        }
        vm->offsets[key] = vm->next - vm->banks[vm->active].start;
        vm->next += length;
        result = size;
    }
    vm_leave();
    return result;
}

int vm_write(RecordKey key, const void *data, uint16_t size)
{
    return vm_append(key, data, size, false);
}

int vm_write_dma(RecordKey key, const void *data, uint16_t size)
{
    return vm_append(key, data, size, true);
}

REGISTER_SYSCFG(vm_store, 1) = {.start = vm_start,
                                .accept = vm_accept,
                                .read = vm_read,
                                .write = vm_write,
                                .write_dma = vm_write_dma};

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
