#include "storage/update_flash.h"
#include "driver/br23.h"
#include "driver/crc.h"
#include "driver/flash.h"
#include "driver/nor.h"
#include "driver/power.h"
#include "kernel/fault.h"
#include "kernel/interrupt.h"
#include "kernel/log.h"
#include "kernel/task.h"
#include "storage/update.h"
#include "storage/update_task.h"
#include "storage/updater.h"
#include <string.h>

extern const uint8_t log_tag_const_i_UPDATE;
#define UPDATE_INFO(...) BR23_INFO(log_tag_const_i_UPDATE, __VA_ARGS__)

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

static void erase_blocks(uint32_t address, unsigned blocks)
{
    if (blocks)
        UPDATE_INFO("Erase blocks at %x, size %x", address, blocks * UPDATE_BLOCK);
    for (unsigned i = 0; i < blocks; i++) {
        watchdog_feed();
        flash_erase(FLASH_BLOCK, address);
        address += UPDATE_BLOCK;
        if (i + 1 < blocks)
            task_delay(1);
    }
}

static void erase_sectors(uint32_t address, unsigned sectors)
{
    if (sectors)
        UPDATE_INFO("Erase sectors at %x, size %x", address, sectors * UPDATE_SECTOR);
    for (unsigned i = 0; i < sectors; i++) {
        watchdog_feed();
        flash_erase(FLASH_SECTOR, address);
        address += UPDATE_SECTOR;
        if (i + 1 < sectors)
            task_delay(1);
    }
}

static void erase_pages(uint32_t address, unsigned pages)
{
    if (pages)
        UPDATE_INFO("Erase pages at %x, size %x", address, pages * UPDATE_PAGE);
    for (unsigned i = 0; i < pages; i++) {
        watchdog_feed();
        flash_erase(FLASH_PAGE, address);
        address += UPDATE_PAGE;
    }
}

/* Finish the partial sector and then the partial block. A sector
 * prefix yields whenever another complete sector remains, even if the
 * next operation is a block erase. */
void update_erase(uint32_t start, unsigned length)
{
    uint32_t address = start;
    unsigned sector = start % UPDATE_BLOCK / UPDATE_SECTOR;
    unsigned page = start % UPDATE_SECTOR / UPDATE_PAGE;

    if (page && length >= UPDATE_PAGE) {
        unsigned remaining = UPDATE_SECTOR / UPDATE_PAGE - page;
        unsigned bytes = remaining * UPDATE_PAGE;
        UPDATE_INFO("Align pages at %x, size %x", address, bytes < length ? bytes : length);
        for (unsigned i = 0; i < remaining; i++) {
            watchdog_feed();
            flash_erase(FLASH_PAGE, address);
            address += UPDATE_PAGE;
            length = length >= UPDATE_PAGE ? length - UPDATE_PAGE : 0;
            if (length < UPDATE_PAGE)
                break;
        }
        sector++;
    }

    if (sector && length >= UPDATE_SECTOR) {
        unsigned remaining = UPDATE_BLOCK / UPDATE_SECTOR - sector;
        for (unsigned i = 0; i < remaining; i++) {
            watchdog_feed();
            flash_erase(FLASH_SECTOR, address);
            address += UPDATE_SECTOR;
            length -= UPDATE_SECTOR;
            if (length < UPDATE_SECTOR)
                break;
            task_delay(1);
        }
    }

    /* Only the final page count is rounded up. A short final sector
     * still uses individual page erases. */
    unsigned blocks = length / UPDATE_BLOCK;
    unsigned sectors = length % UPDATE_BLOCK / UPDATE_SECTOR;
    unsigned pages = length % UPDATE_SECTOR / UPDATE_PAGE;
    if (length % UPDATE_PAGE)
        pages++;

    erase_blocks(address, blocks);
    address += blocks * UPDATE_BLOCK;
    erase_sectors(address, sectors);
    address += sectors * UPDATE_SECTOR;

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
    return boot_state()->map.physical;
}

void update_find_directory(void)
{
    updater.directory = 0;
    SdEntry probe;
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
    SdEntry root;
    flash_read_at(&root, sizeof root, updater.directory);
    if (!update_validate(&root))
        updater.alignment = root.alignment;
}

enum { PRIMARY = 1, SECONDARY = 2, BOTH = PRIMARY | SECONDARY };
static bool find_images(const SdEntry *entry, SdEntry *primary, SdEntry *secondary)
{
    uint8_t i, found = 0;
    for (i = 0; i < UPDATE_BUFFER / sizeof *entry; i++) {
        if (entry->header_crc != update_entry_crc(&entry->data_crc))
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

/* The two start addresses define the slot size. Each directory length
 * field gives the base of that slot, before its leading header. */
bool update_select_image(uint8_t *buffer, uint32_t *base, uint32_t *size)
{
    update_read(buffer, 0, UPDATE_BUFFER);
    uint16_t offset = 0;
    while (offset < UPDATE_BUFFER) {
        update_transform(UINT16_MAX, buffer + offset, 0);
        offset += sizeof(SdEntry);
    }

    SdEntry primary, secondary;
    if (!find_images((SdEntry *)buffer, &primary, &secondary))
        return false;
    uint32_t start = primary.start;
    if (update_base() > start) {
        if (base)
            *base = primary.size;
    } else if (base) {
        *base = secondary.size;
    }
    if (size)
        *size = secondary.start - primary.start;
    return true;
}
