#include "storage/vm.h"
#include "driver/boot.h"
#include "driver/cpu/br23/asm/crc16.h"
#include "driver/flash.h"
#include "kernel/interrupt.h"
#include "storage/header.h"
#include "storage/vm_store.h"
#include "storage/vm_write.h"
#include <string.h>

VmStore vm_volume;

enum {
    /* A partition of this size is erased by sectors even if pages are possible. */
    SECTOR_PARTITION_BYTES = 8192,
    COLLECT_PERCENT = 80
};

void vm_erase_bank(VmBank *bank)
{
    uint32_t address = bank->start;
    if (vm_volume.state.small_pages) {
        uint16_t count = bank->size / FLASH_PAGE_BYTES;
        for (uint16_t i = 0; i < count; i++) {
            if (!flash_erase(FLASH_PAGE, address))
                return;
            address += FLASH_PAGE_BYTES;
        }
    } else {
        uint16_t count = bank->size / FLASH_SECTOR_BYTES;
        for (uint16_t i = 0; i < count; i++) {
            if (!flash_erase(FLASH_SECTOR, address))
                return;
            address += FLASH_SECTOR_BYTES;
        }
    }
    bank->pending = 0;
}

void vm_format(void)
{
    VmState *vm = &vm_volume.state;
    uint32_t marker = VM_CURRENT;
    vm_erase_bank(&vm->banks[0]);
    vm_erase_bank(&vm->banks[1]);
    vm->active = 0;
    flash_write(&marker, vm->banks[0].start, sizeof marker);
    vm->next = vm->banks[vm->active].start + sizeof marker;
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
    /* If an erase was interrupted, the mark of the copied bank is overwritten
     * with the number of the bank that was active. */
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
            break;
    }
}

static void rebuild_index(VmState *vm)
{
    VmHeader header;
    const VmBank *bank = &vm->banks[vm->active];
    uint32_t start = bank->start;
    uint32_t offset = start + sizeof(uint32_t);
    uint32_t end = offset + bank->size;
    do {
        flash_read(header, offset, sizeof header);
        unsigned size = vm_header_length(header);
        uint16_t key = vm_header_key(header);
        uint8_t crc = header[VM_HEADER_CRC];
        uint32_t body = offset + sizeof header;
        if (crc != (uint8_t)CRC16(flash_address(body), size))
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
    os_mutex_create(&vm->lock);
    vm->open = 1;
    return 0;
}

static VmPartition read_partition(void)
{
    VmPartition partition = {.alignment = 0};
    norflash_ioctl(NULL, FLASH_PARTITION, (uintptr_t)&partition);
    return partition;
}

int vm_start(void)
{
    VmPartition partition = read_partition();
    /* Record offsets are relative to a bank and fit in 16 bits. */
    unsigned limit = (unsigned)vm_max_size_config;
    if (!limit || limit > 2 * (UINT16_MAX + 1u))
        return VM_CLOSED;
    unsigned size = partition.size < limit ? partition.size : limit;
    bool pages = partition.alignment == ERASE_BY_PAGE && size < SECTOR_PARTITION_BYTES;
    /* Keep the loader's original geometry. A board that shortens the partition
     * must leave a whole number of erase units in each bank. */
    unsigned unit = pages ? FLASH_PAGE_BYTES : FLASH_SECTOR_BYTES;
    if (size < partition.size && size % (2 * unit))
        return VM_CLOSED;
    return open_vm(partition.start, size, pages);
}

int vm_accept(uint16_t key)
{
    return key >= 1 && key < VM_ITEM_MAX_NUM;
}

void vm_enter(void)
{
    local_irq_disable();
    vm_volume.busy = 1;
    local_irq_enable();
    os_mutex_pend(&vm_volume.state.lock, -1);
}

void vm_leave(void)
{
    local_irq_disable();
    vm_volume.busy = 0;
    local_irq_enable();
    os_mutex_post(&vm_volume.state.lock);
}

int vm_read(uint16_t key, uint8_t *data, uint16_t size)
{
    VmHeader header;
    VmState *vm = &vm_volume.state;
    if (!vm->open)
        return VM_CLOSED;
    if (key >= VM_ITEM_MAX_NUM)
        return VM_BAD_KEY;
    if (!size)
        return 0;

    const uint16_t *slot = &vm->offsets[key];
    vm_enter();
    int result = VM_NO_RECORD;
    if (*slot) {
        /* The CRC covers the whole record, also if the caller wants a part. */
        flash_read(header, vm->banks[vm->active].start + *slot, sizeof header);
        uint16_t length = vm_header_length(header);
        if (header[VM_HEADER_CRC] ==
            (uint8_t)CRC16(flash_address(vm->banks[vm->active].start + *slot + sizeof header),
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
