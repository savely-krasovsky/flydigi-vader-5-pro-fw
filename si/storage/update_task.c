#include "storage/update.h"
#include "driver/flash.h"
#include "driver/power.h"
#include "reconstruction/ram.h"
#include "storage/update_flash.h"
#include "system/message.h"
#include <string.h>

const uint32_t directory_offsets[] = {0, UPDATE_BLOCK};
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
    return (length + UPDATE_SECTOR - 1) & -UPDATE_SECTOR;
}

/* The worker uses one active session. Reload it after callbacks and
 * flash operations before updating its progress or signalling the caller. */
static int write_chunk(void)
{
    Update *session = controller.update;
    if (!session)
        return -1;
    int error = 0;
    if (!session->written) {
        uint16_t chip = boot_info.chip_id;
        SdEntry first;
        memcpy(&first, session->buffer, sizeof first);
        update_transform(chip, &first, 0);
        uint16_t crc = update_header_crc(&first.data_crc);
        session = controller.update;
        if (crc != first.header_crc) {
            /* A bad first chunk releases the semaphore here and again
             * on the common acknowledgement path. */
            semaphore_post(&session->ready);
            error = -1;
        }
    }
    if (!error) {
        uint32_t address = session->base + session->written;
        if (session->erased_until < address + session->chunk_size) {
            uint32_t limit = session->base + session->size;
            uint32_t start = session->erased_until;
            unsigned size = round_sector(session->chunk_size);
            unsigned gap = round_sector(start) - start;
            size = start + size > limit ? limit - start : size + gap;
            update_erase(start, size);
            controller.update->erased_until += size;
        }
        flash_write_at(controller.update->buffer, controller.update->chunk_size, address);
        controller.update->written += controller.update->chunk_size;
    }
    semaphore_post(&controller.update->ready);
    if (controller.update->accepted)
        controller.update->accepted(error);
    return error;
}

static int verify(void)
{
    unsigned remaining = controller.update->length;
    if (controller.update->begin_check)
        controller.update->begin_check();
    uint16_t crc = 0;
    uint8_t *buffer = controller.update->buffer;
    uint32_t address = controller.update->base;
    uint8_t reads = 0;
    if (controller.update->compute) {
        while (remaining) {
            watchdog_feed();
            uint16_t length = controller.update->capacity;
            if (remaining < length)
                length = remaining;
            update_read(buffer, address, length);
            crc = controller.update->compute(crc, buffer, length);
            /* Yield after every six reads, including a short final read. */
            if (reads++ >= 5) {
                task_delay(1);
                reads = 0;
            }
            remaining -= length;
            address += length;
        }
    }
    int match = crc == controller.update->expected_crc;
    if (controller.update->verified)
        controller.update->verified(match);
    return !match;
}

static int commit_image(void)
{
    ImageHeader *active = (ImageHeader *)controller.update->buffer;
    update_read(active, update_base() - sizeof *active, sizeof *active);
    update_transform(UINT16_MAX, active, 0);
    uint16_t crc = update_header_crc(&active->reserved);
    if (active->header_crc != crc)
        return -1;

    ImageHeader *target = (ImageHeader *)controller.update->buffer + 1;
    target->sequence = active->sequence + 1;
    target->image_crc = controller.update->expected_crc;
    target->length = controller.update->length;
    target->header_crc = update_header_crc(&target->reserved);
    update_transform(UINT16_MAX, target, 0);
    flash_write(target, controller.update->base - sizeof *target, sizeof *target);

    uint16_t chip = boot_info.chip_id;
    SdEntry *entry = (SdEntry *)controller.update->buffer;
    update_read(entry, controller.update->base + sizeof *entry, UPDATE_BUFFER);
    for (unsigned offset = sizeof *entry;; offset += sizeof *entry) {
        update_transform(chip, entry, offset);
        if (update_validate(entry))
            break;
        if ((entry->flags & 16) && !(entry->alignment & 3))
            update_erase(entry->start, entry->size);
        if (entry->last)
            break;
        entry++;
    }
    return 0;
}

void update_task(void)
{
    TaskInbox inbox;
    int completion = 0;
    for (;;) {
        if (task_wait(&inbox.message) != MESSAGE_RECEIVED)
            continue;
        switch (inbox.message.type) {
            case UPDATE_WRITE:
                if (write_chunk())
                    goto done;
                break;
            case UPDATE_START: {
                uint32_t base = controller.update->base;
                update_round(controller.update->length);
                controller.update->erased_until = base - sizeof(ImageHeader);
                semaphore_post(&controller.update->ready);
                break;
            }
            case UPDATE_VERIFY:
                if (verify())
                    goto done;
                break;
            case UPDATE_COMMIT: {
                int result = commit_image();
                if (controller.update->complete)
                    completion = controller.update->complete(result);
                if (result || completion)
                    goto done;
                break;
            }
        }
    }
done:
    update_cancel();
}
