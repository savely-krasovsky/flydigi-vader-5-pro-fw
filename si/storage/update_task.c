#include "storage/update.h"
#include "driver/flash.h"
#include "driver/power.h"
#include "reconstruction/ram.h"
#include "storage/update_flash.h"
#include "system/message.h"
#include <string.h>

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

static int write_chunk(Update *session)
{
    if (!session)
        return -1;
    int error = 0;
    if (!session->written) {
        SdEntry first;
        memcpy(&first, session->buffer, sizeof first);
        update_transform(boot_info.chip_id, &first, 0);
        if (update_header_crc(&first.data_crc) != first.header_crc) {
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
            if (start + size > limit)
                size = limit - start;
            else
                size += round_sector(start) - start;
            update_erase(start, size);
            session->erased_until += size;
        }
        flash_write_at(session->buffer, session->chunk_size, address);
        session->written += session->chunk_size;
    }
    semaphore_post(&session->ready);
    if (session->accepted)
        session->accepted(error);
    return error;
}

static int verify(Update *session)
{
    unsigned remaining = session->length;
    if (session->begin_check)
        session->begin_check();
    uint16_t crc = 0;
    uint32_t address = session->base;
    unsigned reads = 0;
    while (remaining && session->compute) {
        watchdog_feed();
        unsigned length = session->capacity;
        if (length > remaining)
            length = remaining;
        update_read(session->buffer, address, length);
        crc = session->compute(crc, session->buffer, length);
        if (++reads == 6) {
            task_delay(1);
            reads = 0;
        }
        remaining -= length;
        address += length;
    }
    int match = crc == session->expected_crc;
    if (session->verified)
        session->verified(match);
    return !match;
}

static int commit_image(Update *session)
{
    ImageHeader *active = (ImageHeader *)session->buffer;
    update_read(active, update_base() - sizeof *active, sizeof *active);
    update_transform(UINT16_MAX, active, 0);
    if (update_header_crc(&active->reserved) != active->header_crc)
        return -1;

    ImageHeader *target = active + 1;
    target->sequence = active->sequence + 1;
    target->image_crc = session->expected_crc;
    target->length = session->length;
    target->header_crc = update_header_crc(&target->reserved);
    update_transform(UINT16_MAX, target, 0);
    flash_write(target, session->base - sizeof *target, sizeof *target);

    SdEntry *directory = (SdEntry *)session->buffer;
    update_read(directory, session->base + sizeof(SdEntry), UPDATE_BUFFER);
    for (unsigned i = 0;; i++) {
        SdEntry *entry = directory + i;
        update_transform(boot_info.chip_id, entry, (i + 1) * sizeof *entry);
        if (update_validate(entry))
            break;
        if ((entry->flags & 16) && !(entry->alignment & 3))
            update_erase(entry->start, entry->size);
        if (entry->last)
            break;
    }
    return 0;
}

void update_task(void)
{
    Message message;
    int completion = 0;
    for (;;) {
        if (task_wait(&message) != MESSAGE_RECEIVED)
            continue;
        Update *session = controller.update;
        switch (message.type) {
            case UPDATE_WRITE:
                if (write_chunk(session))
                    goto done;
                break;
            case UPDATE_START:
                update_round(session->length);
                session->erased_until = session->base - sizeof(ImageHeader);
                semaphore_post(&session->ready);
                break;
            case UPDATE_VERIFY:
                if (verify(session))
                    goto done;
                break;
            case UPDATE_COMMIT: {
                int result = commit_image(session);
                if (session->complete)
                    completion = session->complete(result);
                if (result || completion)
                    goto done;
                break;
            }
        }
    }
done:
    update_cancel();
}
