#include "storage/update_flash.h"
#include "driver/br23.h"
#include "driver/cpu/br23/asm/crc16.h"
#include "driver/flash.h"
#include "driver/nor.h"
#include "driver/cpu/br23/asm/wdt.h"
#include "kernel/fault.h"
#include "kernel/interrupt.h"
#include "kernel/log.h"
#include "storage/update.h"
#include "storage/update_task.h"
#include "storage/updater.h"
#include "system/os/os_api.h"
#include <string.h>

#define UPDATE_INFO(...) BR23_INFO(log_tag_const_i_UPDATE, __VA_ARGS__)

uint16_t update_crc(uint16_t crc, const void *data, uint16_t length)
{
    const uint8_t *bytes = data;
    critical_enter();
    JL_CRC->REG = crc;
    while (length--)
        JL_CRC->FIFO = *bytes++;
    __builtin_pi32v2_csync();
    uint16_t result = JL_CRC->REG;
    local_irq_enable();
    return result;
}

uint16_t update_header_crc(const void *body)
{
    return CRC16(body, sizeof(struct sdfile_file_head) - sizeof(uint16_t));
}

static void erase_blocks(uint32_t address, unsigned blocks)
{
    if (blocks)
        UPDATE_INFO("Erase blocks at %x, size %x", address, blocks * FLASH_BLOCK_BYTES);
    for (unsigned i = 0; i < blocks; i++) {
        wdt_clear();
        flash_erase(FLASH_BLOCK, address);
        address += FLASH_BLOCK_BYTES;
        if (i + 1 < blocks)
            os_time_dly(1);
    }
}

static void erase_sectors(uint32_t address, unsigned sectors)
{
    if (sectors)
        UPDATE_INFO("Erase sectors at %x, size %x", address, sectors * FLASH_SECTOR_BYTES);
    for (unsigned i = 0; i < sectors; i++) {
        wdt_clear();
        flash_erase(FLASH_SECTOR, address);
        address += FLASH_SECTOR_BYTES;
        if (i + 1 < sectors)
            os_time_dly(1);
    }
}

static void erase_pages(uint32_t address, unsigned pages)
{
    if (pages)
        UPDATE_INFO("Erase pages at %x, size %x", address, pages * FLASH_PAGE_BYTES);
    for (unsigned i = 0; i < pages; i++) {
        wdt_clear();
        flash_erase(FLASH_PAGE, address);
        address += FLASH_PAGE_BYTES;
    }
}

/* Erase by pages up to a sector, then by sectors up to a block. The rest goes
 * by the largest unit that fits. */
void update_erase(uint32_t start, unsigned length)
{
    uint32_t address = start;
    unsigned sector = start % FLASH_BLOCK_BYTES / FLASH_SECTOR_BYTES;
    unsigned page = start % FLASH_SECTOR_BYTES / FLASH_PAGE_BYTES;

    if (page && length >= FLASH_PAGE_BYTES) {
        unsigned remaining = FLASH_SECTOR_BYTES / FLASH_PAGE_BYTES - page;
        unsigned bytes = remaining * FLASH_PAGE_BYTES;
        UPDATE_INFO("Align pages at %x, size %x", address, bytes < length ? bytes : length);
        for (unsigned i = 0; i < remaining; i++) {
            wdt_clear();
            flash_erase(FLASH_PAGE, address);
            address += FLASH_PAGE_BYTES;
            length = length >= FLASH_PAGE_BYTES ? length - FLASH_PAGE_BYTES : 0;
            if (length < FLASH_PAGE_BYTES)
                break;
        }
        sector++;
    }

    if (sector && length >= FLASH_SECTOR_BYTES) {
        unsigned remaining = FLASH_BLOCK_BYTES / FLASH_SECTOR_BYTES - sector;
        for (unsigned i = 0; i < remaining; i++) {
            wdt_clear();
            flash_erase(FLASH_SECTOR, address);
            address += FLASH_SECTOR_BYTES;
            length -= FLASH_SECTOR_BYTES;
            if (length < FLASH_SECTOR_BYTES)
                break;
            os_time_dly(1);
        }
    }

    unsigned blocks = length / FLASH_BLOCK_BYTES;
    unsigned sectors = length % FLASH_BLOCK_BYTES / FLASH_SECTOR_BYTES;
    unsigned pages = length % FLASH_SECTOR_BYTES / FLASH_PAGE_BYTES;
    if (length % FLASH_PAGE_BYTES)
        pages++;

    erase_blocks(address, blocks);
    address += blocks * FLASH_BLOCK_BYTES;
    erase_sectors(address, sectors);
    address += sectors * FLASH_SECTOR_BYTES;

    erase_pages(address, pages);
}

unsigned update_read(void *data, uint32_t address, unsigned length)
{
    return nor_read(data, address, length);
}

unsigned update_round(unsigned length)
{
    unsigned alignment = updater.alignment;
    if (!alignment) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    unsigned unit = alignment == ERASE_BY_SECTOR ? FLASH_SECTOR_BYTES : 0;
    if (alignment == ERASE_BY_PAGE)
        unit = FLASH_PAGE_BYTES;
    if (unit)
        length = (length + unit - 1) & -unit;
    return length;
}

uint16_t update_entry_crc(const void *body)
{
    return CRC16(body, sizeof(struct sdfile_file_head) - sizeof(uint16_t));
}

int update_validate(const struct sdfile_file_head *entry)
{
    enum { BAD_CRC = -1, NO_ENTRY = -2 };
    if (!entry)
        return NO_ENTRY;
    uint16_t crc = update_entry_crc(&entry->data_crc);
    return entry->head_crc == crc ? 0 : BAD_CRC;
}

/* The seed of each chunk depends on its offset in words. */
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
    transform_chunks(seed, header, sizeof(struct sdfile_file_head), offset,
                     sizeof(struct sdfile_file_head));
}

uint32_t update_base(void)
{
    return boot_state()->map.physical;
}

void update_find_directory(void)
{
    updater.directory = 0;
    struct sdfile_file_head probe;
    unsigned count = sizeof directory_offsets / sizeof *directory_offsets;
    for (unsigned i = 0; i < count; i++) {
        unsigned offset = directory_offsets[i];
        update_read(&probe, offset, sizeof probe);
        update_transform(UINT16_MAX, &probe, 0);
        if (!update_validate(&probe)) {
            updater.directory = offset;
            break;
        }
    }
}

void update_read_alignment(void)
{
    struct sdfile_file_head root;
    flash_read_at(&root, sizeof root, updater.directory);
    if (!update_validate(&root))
        updater.alignment = root.res;
}

enum { PRIMARY = 1u << 0, SECONDARY = 1u << 1, BOTH = PRIMARY | SECONDARY };

static bool find_images(const struct sdfile_file_head *entry, struct sdfile_file_head *primary,
                        struct sdfile_file_head *secondary)
{
    uint8_t i, found = 0;
    for (i = 0; i < UPDATE_BUFFER / sizeof *entry; i++) {
        if (entry->head_crc != update_entry_crc(&entry->data_crc))
            break;
        if (!memcmp(entry->name, primary_image, sizeof primary_image)) {
            memcpy(primary, entry, sizeof *primary);
            found |= PRIMARY;
        } else if (!memcmp(entry->name, secondary_image, sizeof secondary_image)) {
            memcpy(secondary, entry, sizeof *secondary);
            found |= SECONDARY;
        }
        if (found == BOTH)
            break;
        ++entry;
    }
    return found == BOTH;
}

/* The image that does not run is replaced. Here the size of an entry is the
 * address of its slot, before the header, and the two starts give the size of
 * a slot. */
bool update_select_image(uint8_t *buffer, uint32_t *base, uint32_t *size)
{
    update_read(buffer, 0, UPDATE_BUFFER);
    uint16_t offset = 0;
    while (offset < UPDATE_BUFFER) {
        update_transform(UINT16_MAX, buffer + offset, 0);
        offset += sizeof(struct sdfile_file_head);
    }

    struct sdfile_file_head primary, secondary;
    if (!find_images((struct sdfile_file_head *)buffer, &primary, &secondary))
        return false;
    uint32_t start = primary.addr;
    if (base)
        *base = update_base() > start ? primary.len : secondary.len;
    if (size)
        *size = secondary.addr - primary.addr;
    return true;
}
