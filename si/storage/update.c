#include "storage/update.h"
#include "driver/flash.h"
#include "reconstruction/ram.h"
#include "storage/update_flash.h"
#include "system/heap.h"
#include "system/message.h"
#include "system/task_config.h"
#include <string.h>

static const uint32_t directory_offsets[] = {0, UPDATE_BLOCK};
static const char primary_image[] = "app_dir_head";
static const char secondary_image[] = "app_dir_head2";

static void read_geometry(void)
{
    controller.update_directory = 0;
    SdEntry root;
    for (unsigned i = 0; i < sizeof directory_offsets / sizeof *directory_offsets; i++) {
        update_read(&root, directory_offsets[i], sizeof root);
        update_transform(UINT16_MAX, &root, 0);
        if (!update_validate(&root)) {
            controller.update_directory = directory_offsets[i];
            break;
        }
    }

    flash_read_at(&root, sizeof root, controller.update_directory);
    if (!update_validate(&root))
        controller.update_alignment = root.alignment;
}

/* The two directory entries give the distance between image slots in
 * their start fields. Each size field supplies the alternate base. */
static int select_image(Update *session)
{
    SdEntry *entries = (SdEntry *)session->buffer;
    unsigned count = UPDATE_BUFFER / sizeof *entries;
    update_read(entries, 0, UPDATE_BUFFER);
    for (unsigned i = 0; i < count; i++)
        update_transform(UINT16_MAX, &entries[i], 0);

    const SdEntry *primary = NULL, *secondary = NULL;
    for (unsigned i = 0; i < count; i++) {
        const SdEntry *entry = entries + i;
        if (entry->header_crc != update_entry_crc(&entry->data_crc))
            break;
        if (!memcmp(entry->name, primary_image, sizeof primary_image))
            primary = entry;
        else if (!memcmp(entry->name, secondary_image, sizeof secondary_image))
            secondary = entry;
        if (primary && secondary) {
            const SdEntry *target = update_base() > primary->start ? primary : secondary;
            session->base = target->size + sizeof(SdEntry);
            session->size = secondary->start - primary->start;
            return 1;
        }
    }
    return 0;
}

static int begin(const UpdateRequest *request)
{
    uint16_t capacity = request->chunk_size;
    if (capacity < UPDATE_BUFFER)
        capacity = UPDATE_BUFFER;
    while (controller.update)
        update_cancel();
    size_t size = sizeof(Update) + capacity;
    controller.update = malloc(size);
    if (!controller.update)
        return 0;
    memset(controller.update, 0, size);
    Update *session = controller.update;
    session->buffer = (uint8_t *)(session + 1);
    session->capacity = capacity;
    session->expected_crc = request->crc;
    session->length = request->length;
    read_geometry();
    if (!select_image(session)) {
        free(session);
        controller.update = NULL;
        return 0;
    }
    session->written = 0;
    session->chunk_size = 0;
    semaphore_create(&session->ready, 0);
    task_launch(update_task, update_name);
    unsigned length = update_round(request->length);
    return controller.update && length <= controller.update->size;
}

int update_submit(unsigned action, const void *data, uint16_t length)
{
    Update *session = controller.update;
    switch (action) {
        case UPDATE_BEGIN:
            if (!begin(data)) {
                update_abort();
                return 1;
            }
            task_post(update_name, UPDATE_START, 0, NULL);
            break;
        case UPDATE_DATA: {
            if (!session)
                return -1;
            if (length > session->capacity)
                return -3;
            memcpy(session->buffer, data, length);
            session->chunk_size = length;
            session->accepted = update_ack;
            uint32_t args[2] = {0, 0};
            task_post(update_name, UPDATE_WRITE, 2, args);
            break;
        }
        case UPDATE_END:
            if (session) {
                session->begin_check = NULL;
                session->compute = update_crc;
                session->verified = update_checked;
                task_post(update_name, UPDATE_VERIFY, 0, NULL);
            }
            return 0;
        default:
            return 0;
    }
    semaphore_wait(&controller.update->ready, 0);
    return 0;
}

int update_wait(void)
{
    uint8_t retries = 0;
    while (!controller.update_ready) {
        task_delay(2);
        if (++retries > 100) {
            controller.update_ready = 0;
            return 1;
        }
    }
    uint8_t error = controller.update_result;
    controller.update_ready = 0;
    return !!error;
}
