#include "storage/update_flash.h"
#include "driver/br23.h"
#include "driver/crc.h"
#include "driver/flash.h"
#include "driver/nor.h"
#include "driver/power.h"
#include "reconstruction/ram.h"
#include "system/fault.h"
#include "system/interrupt.h"
#include "system/task.h"

uint16_t update_crc(uint16_t crc, const void *data, uint16_t length)
{
    const uint8_t *bytes = data;
    critical_enter();
    CRC->result = crc;
    while (length--)
        CRC->input = *bytes++;
    __builtin_pi32v2_csync();
    uint16_t result = CRC->result;
    interrupt_unlock();
    return result;
}

uint16_t update_header_crc(const void *body)
{
    return crc16(body, sizeof(SdEntry) - sizeof(uint16_t));
}

static void erase(EraseUnit unit, uint32_t address)
{
    watchdog_feed();
    flash_erase(unit, address);
}

void update_erase(uint32_t address, unsigned length)
{
    unsigned sector = address % UPDATE_BLOCK / UPDATE_SECTOR;
    unsigned page = address % UPDATE_SECTOR / UPDATE_PAGE;
    if (page && length >= UPDATE_PAGE) {
        for (; page < UPDATE_SECTOR / UPDATE_PAGE && length >= UPDATE_PAGE; page++) {
            erase(FLASH_PAGE, address);
            address += UPDATE_PAGE;
            length -= UPDATE_PAGE;
        }
        sector++;
    }
    if (sector) {
        for (; sector < UPDATE_BLOCK / UPDATE_SECTOR && length >= UPDATE_SECTOR; sector++) {
            erase(FLASH_SECTOR, address);
            address += UPDATE_SECTOR;
            length -= UPDATE_SECTOR;
            if (length >= UPDATE_SECTOR)
                task_delay(1);
        }
    }
    while (length >= UPDATE_BLOCK) {
        erase(FLASH_BLOCK, address);
        address += UPDATE_BLOCK;
        length -= UPDATE_BLOCK;
        if (length >= UPDATE_BLOCK)
            task_delay(1);
    }
    while (length >= UPDATE_SECTOR) {
        erase(FLASH_SECTOR, address);
        address += UPDATE_SECTOR;
        length -= UPDATE_SECTOR;
        if (length >= UPDATE_SECTOR)
            task_delay(1);
    }
    for (unsigned i = 0; i < length; i += UPDATE_PAGE)
        erase(FLASH_PAGE, address + i);
}

/* The directory helpers share short calls in the flash update module. */
#pragma code_seg(".text.update.directory")

unsigned update_read(void *data, uint32_t address, unsigned length)
{
    return nor_read(data, address, length);
}

unsigned update_round(unsigned length)
{
    unsigned alignment = controller.update_alignment;
    if (!alignment) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    unsigned unit = alignment == 16 ? UPDATE_SECTOR : 0;
    if (alignment == 1)
        unit = UPDATE_PAGE;
    if (unit)
        length = (length + unit - 1) & -unit;
    return length;
}

uint16_t update_entry_crc(const void *body)
{
    return crc16(body, sizeof(SdEntry) - sizeof(uint16_t));
}

int update_validate(const SdEntry *entry)
{
    if (!entry)
        return -2;
    uint16_t crc = update_entry_crc(&entry->data_crc);
    return entry->header_crc == crc ? 0 : -1;
}

#pragma code_seg()

/* The directory passes one complete entry to the SDK chunk loop.
 * The offset advances in bytes, the per-chunk seed uses a word index. */
static void transform_chunks(uint16_t seed, uint8_t *data, uint16_t remaining, uint32_t offset,
                             uint8_t unit)
{
    while (remaining) {
        unsigned chunk = remaining < unit ? remaining : unit;
        flash_whiten(seed ^ (offset >> 2), data, chunk);
        data += chunk;
        offset += chunk;
        remaining -= chunk;
    }
}

void update_transform(uint16_t seed, void *header, uint32_t offset)
{
    transform_chunks(seed, header, sizeof(SdEntry), offset, sizeof(SdEntry));
}

uint32_t update_base(void)
{
    return boot_info.map.physical;
}
