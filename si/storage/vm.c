#include "storage/vm.h"
#include "driver/flash.h"
#include "reconstruction/ram.h"
#include "driver/crc.h"
#include "storage/header.h"
#include "system/interrupt.h"
#include <string.h>

enum {
    MAX_PARTITION = 16384,
    MIN_SECTORS = 8192,
    COLLECT_PERCENT = 80,
    VM_CLOSED = -250,
    VM_NO_SPACE = -251,
    VM_NO_RECORD = -252,
    VM_TOO_LONG = -254,
    VM_BAD_KEY = -256
};

/* The mark can advance from COPYING to COPIED to CURRENT with only
 * one-to-zero bit transitions. The other bank is erased after COPIED. */
enum { COPYING = 0xddeebb77, COPIED = 0xddeeaa55, CURRENT = 0x55aaaa55 };

static void vm_erase_bank(VmBank *bank)
{
    bool small = controller.vm.small_pages;
    unsigned unit = small ? 256 : 4096;
    unsigned count = bank->size / unit;
    uint32_t address = bank->start;
    for (unsigned i = 0; i < count; i++) {
        if (!flash_erase(small ? FLASH_PAGE : FLASH_SECTOR, address))
            return;
        address += unit;
    }
    bank->pending = 0;
}

static void mark_bank(const VmBank *bank, uint32_t marker)
{
    flash_write(&marker, bank->start, sizeof marker);
}

static void vm_format(void)
{
    VmState *vm = &controller.vm;
    vm_erase_bank(&vm->banks[0]);
    vm_erase_bank(&vm->banks[1]);
    vm->active = 0;
    mark_bank(&vm->banks[0], CURRENT);
    vm->next = vm->banks[vm->active].start + sizeof(uint32_t);
    memset(vm->offsets, 0, sizeof vm->offsets);
}

static bool vm_erased(uint32_t offset, unsigned size)
{
    const uint8_t *bytes = flash_address(offset);
    while (size--)
        if (*bytes++ != 0xff)
            return false;
    return true;
}

static void vm_collect(void)
{
    VmState *vm = &controller.vm;
    VmBank *source = &vm->banks[vm->active];
    VmBank *spare = &vm->banks[!vm->active];
    if (spare->pending)
        return;
    vm->next = spare->start + sizeof(uint32_t);
    mark_bank(spare, COPYING);
    for (unsigned key = 0; key < VM_KEYS; key++) {
        if (!vm->offsets[key])
            continue;
        uint32_t from = source->start + vm->offsets[key];
        RecordHeader header;
        flash_read(&header, from, sizeof header);
        unsigned length = sizeof header + header.length;
        if (vm->next + length > spare->start + spare->size) {
            vm_format();
            return;
        }
        uint8_t buffer[256];
        for (unsigned copied = 0; copied < length;) {
            unsigned chunk = length - copied;
            if (chunk > sizeof buffer)
                chunk = sizeof buffer;
            flash_read(buffer, from + copied, chunk);
            flash_write(buffer, vm->next + copied, chunk);
            copied += chunk;
        }
        vm->offsets[key] = vm->next - spare->start;
        vm->next += length;
    }
    mark_bank(spare, COPIED);
    vm_erase_bank(source);
    vm->active ^= 1;
    mark_bank(spare, CURRENT);
}

static int vm_needs_collection(void)
{
    VmState *vm = &controller.vm;
    VmBank *active = &vm->banks[vm->active];
    return vm->next > active->start + active->size * vm->threshold / 100;
}

static void select_bank(VmState *vm)
{
    uint32_t first, second;
    flash_read(&first, vm->banks[0].start, sizeof first);
    flash_read(&second, vm->banks[1].start, sizeof second);
    switch (first) {
        case 0:
        case UINT32_MAX:
        case COPYING:
            if (second == CURRENT)
                vm->active = 1;
            else
                vm_format();
            break;
        case COPIED:
            mark_bank(&vm->banks[0], vm->active);
            vm->active = 0;
            break;
        case CURRENT:
            if (second == COPIED) {
                mark_bank(&vm->banks[1], vm->active);
                vm->active = 1;
            } else {
                vm->active = 0;
            }
            break;
        default:
            vm_format();
    }
}

static void rebuild_index(VmState *vm)
{
    VmBank *bank = &vm->banks[vm->active];
    uint32_t offset = bank->start + sizeof(uint32_t);
    do {
        RecordHeader header;
        flash_read(&header, offset, sizeof header);
        uint32_t body = offset + sizeof header;
        if ((uint8_t)crc16(flash_address(body), header.length) != header.crc)
            break;
        /* Later records replace earlier occurrences of the same key. */
        vm->offsets[header.key] = offset - bank->start;
        offset = body + header.length;
    } while (offset < bank->start + bank->size);
    vm->next = offset;
    if (!vm_erased(offset, bank->start + bank->size - offset))
        vm_collect();
    if (vm_needs_collection())
        vm_collect();
}

int vm_start(void)
{
    VmState *vm = &controller.vm;
    VmPartition partition = {.alignment = 0};
    flash_control(FLASH_PARTITION, (uintptr_t)&partition);
    if (vm->open) {
        flash_reset();
        return 0;
    }
    unsigned size = partition.size < MAX_PARTITION ? partition.size : MAX_PARTITION;
    vm->small_pages = size < MIN_SECTORS && partition.alignment == 1;
    memset(vm->offsets, 0, sizeof vm->offsets);
    vm->banks[0].start = partition.start;
    vm->banks[0].size = vm->banks[1].size = size / 2;
    vm->banks[1].start = partition.start + size / 2;
    vm->threshold = COLLECT_PERCENT;
    select_bank(vm);
    VmBank *spare = &vm->banks[!vm->active];
    if (!vm_erased(spare->start, spare->size))
        vm_erase_bank(spare);
    rebuild_index(vm);
    mutex_create(&vm->lock);
    vm->open = 1;
    return 0;
}

static void vm_enter(void)
{
    interrupt_lock();
    controller.vm_busy = 1;
    interrupt_unlock();
    mutex_lock(&controller.vm.lock, UINT32_MAX);
}

static void vm_leave(void)
{
    interrupt_lock();
    controller.vm_busy = 0;
    interrupt_unlock();
    mutex_unlock(&controller.vm.lock);
}

int vm_read(RecordKey key, void *data, unsigned size)
{
    VmState *vm = &controller.vm;
    if (!vm->open)
        return VM_CLOSED;
    if (key >= VM_KEYS)
        return VM_BAD_KEY;
    if (!size)
        return 0;
    vm_enter();
    int result = VM_NO_RECORD;
    if (vm->offsets[key]) {
        uint32_t offset = vm->banks[vm->active].start + vm->offsets[key];
        RecordHeader header;
        flash_read(&header, offset, sizeof header);
        offset += sizeof header;
        if ((uint8_t)crc16(flash_address(offset), header.length) == header.crc) {
            if (size > header.length)
                size = header.length;
            flash_read(data, offset, size);
            result = size;
        }
    }
    vm_leave();
    return result;
}
