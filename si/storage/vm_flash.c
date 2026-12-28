#include "driver/flash.h"
#include "driver/flash_program.h"
#include "storage/vm_store.h"
#include "storage/vm_write.h"
#include <string.h>

unsigned flash_write_at(const void *data, unsigned size, uint32_t offset)
{
    return flash_program(data, size, offset, false);
}

unsigned flash_write(const void *data, uint32_t offset, unsigned size)
{
    /* The VM interface reports the request size even for a rejected write. */
    flash_write_at(data, size, offset);
    return size;
}

static const uint32_t erase_masks[] = {0xffff0000, 0xfffff000, 0xffffff00};
static const unsigned erase_commands[] = {ERASE_BLOCK, ERASE_SECTOR, ERASE_PAGE};

int flash_erase(EraseUnit unit, uint32_t offset)
{
    if (unit < FLASH_BLOCK || unit > FLASH_PAGE)
        return 0;
    flash_control(erase_commands[unit - 1], offset & erase_masks[unit - 1]);
    return 1;
}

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
