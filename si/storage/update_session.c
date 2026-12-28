#include "kernel/heap.h"
#include "kernel/message.h"
#include "kernel/task_config.h"
#include "storage/update.h"
#include "storage/update_flash.h"
#include "storage/updater.h"
#include <string.h>

/* The BR23 HID configuration disables the UPDATE information channel. */
const uint8_t log_tag_const_i_UPDATE = 0;

bool update_begin(uint32_t crc, uint32_t length, uint16_t capacity)
{
    while (updater.session)
        update_cancel();
    unsigned bytes = capacity > UPDATE_BUFFER ? capacity : UPDATE_BUFFER;
    size_t size = sizeof(Update) + bytes;
    updater.session = malloc(size);
    if (!updater.session)
        goto failed;
    memset(updater.session, 0, size);
    Update *session = updater.session;
    session->buffer = (uint8_t *)(session + 1);
    session->capacity = bytes;
    session->expected_crc = crc;
    session->length = length;

    /* The updater reloads the shared session after directory I/O. */
    update_find_directory();
    update_read_alignment();
    session = updater.session;
    if (!update_select_image(session->buffer, &session->base, &session->size))
        goto failed;
    session = updater.session;
    session->base += sizeof(SdEntry);
    session->written = 0;
    session->chunk_size = 0;
    semaphore_create(&session->ready, 0);
    task_launch(update_task, update_name);
    return true;

failed:
    if (updater.session) {
        free(updater.session);
        updater.session = NULL;
    }
    return false;
}

bool update_fits(unsigned length)
{
    unsigned rounded = update_round(length);
    return updater.session && rounded <= updater.session->size;
}

int update_write_chunk(const void *data, uint16_t length)
{
    Update *session = updater.session;
    if (!session)
        return -1;
    if (length > session->capacity)
        return -3;
    memcpy(session->buffer, data, length);
    updater.session->chunk_size = length;
    updater.session->accepted = update_ack;
    /* The send path copies two reserved words verbatim. The
     * worker reads the chunk from the session and uses neither. */
    uint8_t reserved[2 * sizeof(uint32_t)];
    task_post(update_name, UPDATE_WRITE, 2, reserved);
    semaphore_wait(&updater.session->ready, 0);
    return 0;
}
