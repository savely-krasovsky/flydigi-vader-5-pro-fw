#include "storage/update.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "storage/update_flash.h"
#include "system/heap.h"
#include "system/message.h"
#include "system/task_config.h"
#include <string.h>

/* The BR23 HID configuration disables the UPDATE information channel. */
const uint8_t log_tag_const_i_UPDATE = 0;

#pragma code_seg(".text.update.client")

bool update_begin(uint32_t crc, uint32_t length, uint16_t capacity)
{
    while (controller.update)
        update_cancel();
    unsigned bytes = capacity > UPDATE_BUFFER ? capacity : UPDATE_BUFFER;
    size_t size = sizeof(Update) + bytes;
    controller.update = malloc(size);
    if (!controller.update)
        goto failed;
    memset(controller.update, 0, size);
    Update *session = controller.update;
    session->buffer = (uint8_t *)(session + 1);
    session->capacity = bytes;
    session->expected_crc = crc;
    session->length = length;

    /* The updater reloads the shared session after directory I/O. */
    update_find_directory();
    update_read_alignment();
    session = controller.update;
    if (!update_select_image(session->buffer, &session->base, &session->size))
        goto failed;
    session = controller.update;
    session->base += sizeof(SdEntry);
    session->written = 0;
    session->chunk_size = 0;
    semaphore_create(&session->ready, 0);
    task_launch(update_task, catalog.update_name);
    return true;

failed:
    if (controller.update) {
        free(controller.update);
        controller.update = NULL;
    }
    return false;
}

bool update_fits(unsigned length)
{
    unsigned rounded = update_round(length);
    return controller.update && rounded <= controller.update->size;
}

int update_write_chunk(const void *data, uint16_t length)
{
    Update *session = controller.update;
    if (!session)
        return -1;
    if (length > session->capacity)
        return -3;
    memcpy(session->buffer, data, length);
    controller.update->chunk_size = length;
    controller.update->accepted = update_ack;
    /* The send path copies two reserved words verbatim. The
     * worker reads the chunk from the session and uses neither. */
    uint8_t reserved[2 * sizeof(uint32_t)];
    task_post(catalog.update_name, UPDATE_WRITE, 2, reserved);
    semaphore_wait(&controller.update->ready, 0);
    return 0;
}
