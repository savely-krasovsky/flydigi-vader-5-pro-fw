#include "storage/update_task.h"
#include "driver/flash.h"
#include "driver/cpu/br23/asm/wdt.h"
#include "kernel/message.h"
#include "storage/update.h"
#include "storage/update_flash.h"
#include "storage/updater.h"
#include "system/os/os_api.h"
#include <stdbool.h>
#include <string.h>

const uint32_t directory_offsets[] = {0, FLASH_BLOCK_BYTES};
const char primary_image[] = "app_dir_head";
const char secondary_image[] = "app_dir_head2";

typedef struct {
    uint16_t header_crc, reserved, image_crc, sequence;
    uint32_t length;
    uint8_t metadata[20];
} ImageHeader;

_Static_assert(sizeof(ImageHeader) == 32 && offsetof(ImageHeader, image_crc) == 4 &&
                   offsetof(ImageHeader, length) == 8,
               "Image slot header");

static unsigned round_sector(unsigned length)
{
    return (length + FLASH_SECTOR_BYTES - 1) & -FLASH_SECTOR_BYTES;
}

static bool first_entry_is_good(const Update *session)
{
    uint16_t chip = boot_state()->chip_id;
    struct sdfile_file_head first;
    memcpy(&first, session->buffer, sizeof first);
    update_transform(chip, &first, 0);
    uint16_t crc = update_header_crc(&first.data_crc);
    return crc == first.head_crc;
}

/* Erase whole sectors up to the end of the chunk. */
static void erase_for_chunk(const Update *session)
{
    uint32_t limit = session->base + session->size;
    uint32_t start = session->erased_until;
    unsigned size = round_sector(session->chunk_size);
    unsigned gap = round_sector(start) - start;
    size = start + size > limit ? limit - start : size + gap;
    update_erase(start, size);
    updater.session->erased_until += size;
}

/* The session is read again after each call that can wait. */
static int write_chunk(void)
{
    Update *session = updater.session;
    if (!session)
        return -1;
    int error = 0;
    if (!session->written) {
        bool good = first_entry_is_good(session);
        session = updater.session;
        if (!good) {
            /* The semaphore is posted here and once more below. */
            semaphore_post(&session->ready);
            error = -1;
        }
    }
    if (!error) {
        uint32_t address = session->base + session->written;
        if (session->erased_until < address + session->chunk_size)
            erase_for_chunk(session);
        flash_write_at(updater.session->buffer, updater.session->chunk_size, address);
        updater.session->written += updater.session->chunk_size;
    }
    semaphore_post(&updater.session->ready);
    if (updater.session->accepted)
        updater.session->accepted(error);
    return error;
}

static int verify(void)
{
    enum { READS_PER_YIELD = 6 };
    unsigned remaining = updater.session->length;
    if (updater.session->begin_check)
        updater.session->begin_check();
    uint16_t crc = 0;
    uint8_t *buffer = updater.session->buffer;
    uint32_t address = updater.session->base;
    uint8_t reads = 0;
    if (updater.session->compute) {
        while (remaining) {
            wdt_clear();
            uint16_t length = updater.session->capacity;
            if (remaining < length)
                length = remaining;
            update_read(buffer, address, length);
            crc = updater.session->compute(crc, buffer, length);
            if (++reads >= READS_PER_YIELD) {
                os_time_dly(1);
                reads = 0;
            }
            remaining -= length;
            address += length;
        }
    }
    int match = crc == updater.session->expected_crc;
    if (updater.session->verified)
        updater.session->verified(match);
    return !match;
}

/* Erase the files that the new image marks for it. */
static void erase_marked_files(void)
{
    uint16_t chip = boot_state()->chip_id;
    struct sdfile_file_head *entry = (struct sdfile_file_head *)updater.session->buffer;
    update_read(entry, updater.session->base + sizeof *entry, UPDATE_BUFFER);
    for (unsigned offset = sizeof *entry;; offset += sizeof *entry) {
        update_transform(chip, entry, offset);
        if (update_validate(entry))
            break;
        if ((entry->attr & SD_ABSOLUTE) && !(entry->res & 3))
            update_erase(entry->addr, entry->len);
        if (entry->index)
            break;
        entry++;
    }
}

/* Write the header of the new image, with the next sequence number. */
static int commit_image(void)
{
    ImageHeader *active = (ImageHeader *)updater.session->buffer;
    update_read(active, update_base() - sizeof *active, sizeof *active);
    update_transform(UINT16_MAX, active, 0);
    uint16_t crc = update_header_crc(&active->reserved);
    if (active->header_crc != crc)
        return -1;

    ImageHeader *target = (ImageHeader *)updater.session->buffer + 1;
    target->sequence = active->sequence + 1;
    target->image_crc = updater.session->expected_crc;
    target->length = updater.session->length;
    target->header_crc = update_header_crc(&target->reserved);
    update_transform(UINT16_MAX, target, 0);
    flash_write(target, updater.session->base - sizeof *target, sizeof *target);
    erase_marked_files();
    return 0;
}

/* Returns true if the update is over. */
static bool handle(uint32_t type)
{
    switch (type) {
        case UPDATE_WRITE:
            return write_chunk();
        case UPDATE_START: {
            uint32_t base = updater.session->base;
            update_round(updater.session->length);
            updater.session->erased_until = base - sizeof(ImageHeader);
            semaphore_post(&updater.session->ready);
            return false;
        }
        case UPDATE_VERIFY:
            return verify();
        case UPDATE_COMMIT: {
            int result = commit_image();
            int completion = 0;
            if (updater.session->complete)
                completion = updater.session->complete(result);
            return result || completion;
        }
        default:
            return false;
    }
}

void update_task(void *arg)
{
    (void)arg;
    TaskInbox inbox;
    bool done = false;
    while (!done) {
        if (task_wait(&inbox.message) == MESSAGE_RECEIVED)
            done = handle(inbox.message.type);
    }
    update_cancel();
}
