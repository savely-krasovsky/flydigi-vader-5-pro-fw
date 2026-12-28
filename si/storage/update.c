#include "storage/update.h"
#include "kernel/heap.h"
#include "driver/p33.h"
#include "kernel/message.h"
#include "kernel/task.h"
#include "kernel/task_config.h"
#include "kernel/task_timer.h"
#include "storage/update_flash.h"
#include "storage/update_task.h"
#include "storage/updater.h"
#include <string.h>

Updater updater;

int update_submit(unsigned action, const void *data, unsigned length)
{
    switch (action) {
        case UPDATE_BEGIN: {
            const UpdateRequest *request = data;
            if (!update_begin(request->crc, request->length, request->chunk_size) ||
                !update_fits(request->length)) {
                update_abort();
                return 1;
            }
            task_post(update_name, UPDATE_START, 0, NULL);
            semaphore_wait(&updater.session->ready, 0);
            return 0;
        }
        case UPDATE_DATA:
            return update_write_chunk(data, length);
        case UPDATE_END: {
            Update *session = updater.session;
            if (session) {
                session->begin_check = NULL;
                session->compute = update_crc;
                session->verified = update_checked;
                task_post(update_name, UPDATE_VERIFY, 0, NULL);
            }
            return 0;
        }
        default:
            return 0;
    }
}

int update_wait(void)
{
    uint8_t retries = 0;
    while (!updater.ready) {
        task_delay(2);
        if (++retries > 100) {
            updater.ready = 0;
            return 1;
        }
    }
    uint8_t error = updater.result;
    updater.ready = 0;
    return !!error;
}

int update_ack(int error)
{
    updater.ready = 1;
    updater.result = error;
    updater.chunks++;
    return 0;
}

void update_restart(void *argument)
{
    (void)argument;
    p33_reset();
}

int update_complete(int error)
{
    if (!error)
        timer_once(NULL, update_restart, 2000);
    return 0;
}

/* Cancellation and verification share the short abort path. */

void update_cancel(void)
{
    if (updater.session) {
        free(updater.session);
        updater.session = NULL;
        task_terminate(update_name);
    }
}

void update_abort(void)
{
    update_cancel();
}

int update_checked(int match)
{
    if (match) {
        updater.status = 1;
        if (updater.session) {
            updater.session->complete = update_complete;
            task_post(update_name, UPDATE_COMMIT, 0, NULL);
        }
    } else {
        updater.status = 2;
        update_abort();
    }
    return 0;
}

uint8_t update_status(void)
{
    return updater.status;
}

void update_set_status(uint8_t status)
{
    updater.status = status;
}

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
