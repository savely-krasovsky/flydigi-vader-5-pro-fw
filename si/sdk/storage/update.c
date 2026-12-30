#include "storage/update.h"
#include "driver/cpu/br23/asm/power_interface.h"
#include "kernel/heap.h"
#include "kernel/task_config.h"
#include "system/task.h"
#include "kernel/task_timer.h"
#include "storage/update_flash.h"
#include "storage/update_task.h"
#include "storage/updater.h"
#include "system/os/os_api.h"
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
            os_taskq_post_type(update_name, UPDATE_START, 0, NULL);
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
                os_taskq_post_type(update_name, UPDATE_VERIFY, 0, NULL);
            }
            return 0;
        }
        default:
            return 0;
    }
}

int update_wait(void)
{
    enum { POLL_TICKS = 2, MAX_POLLS = 100 };
    uint8_t retries = 0;
    while (!updater.ready) {
        os_time_dly(POLL_TICKS);
        if (++retries > MAX_POLLS) {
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
    p33_soft_reset();
}

int update_complete(int error)
{
    enum { RESTART_DELAY_MS = 2000 };
    if (!error)
        timer_once(NULL, update_restart, RESTART_DELAY_MS);
    return 0;
}

void update_cancel(void)
{
    if (updater.session) {
        free(updater.session);
        updater.session = NULL;
        task_kill(update_name);
    }
}

void update_abort(void)
{
    update_cancel();
}

int update_checked(int match)
{
    if (match) {
        updater.status = IMAGE_ACCEPTED;
        if (updater.session) {
            updater.session->complete = update_complete;
            os_taskq_post_type(update_name, UPDATE_COMMIT, 0, NULL);
        }
    } else {
        updater.status = IMAGE_REJECTED;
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

const uint8_t log_tag_const_i_UPDATE = 0;

static Update *new_session(uint16_t capacity)
{
    unsigned bytes = capacity > UPDATE_BUFFER ? capacity : UPDATE_BUFFER;
    size_t size = sizeof(Update) + bytes;
    updater.session = malloc(size);
    if (!updater.session)
        return NULL;
    memset(updater.session, 0, size);
    Update *session = updater.session;
    session->buffer = (uint8_t *)(session + 1);
    session->capacity = bytes;
    return session;
}

bool update_begin(uint32_t crc, uint32_t length, uint16_t capacity)
{
    while (updater.session)
        update_cancel();
    Update *session = new_session(capacity);
    if (!session)
        return false;
    session->expected_crc = crc;
    session->length = length;

    update_find_directory();
    update_read_alignment();
    session = updater.session;
    if (!update_select_image(session->buffer, &session->base, &session->size)) {
        if (updater.session) {
            free(updater.session);
            updater.session = NULL;
        }
        return false;
    }
    session = updater.session;
    session->base += sizeof(struct sdfile_file_head);
    session->written = 0;
    session->chunk_size = 0;
    semaphore_create(&session->ready, 0);
    task_create(update_task, NULL, update_name);
    return true;
}

bool update_fits(unsigned length)
{
    unsigned rounded = update_round(length);
    return updater.session && rounded <= updater.session->size;
}

int update_write_chunk(const void *data, uint16_t length)
{
    enum { NO_SESSION = -1, TOO_LONG = -3 };
    Update *session = updater.session;
    if (!session)
        return NO_SESSION;
    if (length > session->capacity)
        return TOO_LONG;
    memcpy(session->buffer, data, length);
    updater.session->chunk_size = length;
    updater.session->accepted = update_ack;
    /* The task finds the chunk in the session and does not use the arguments. */
    enum { UNUSED_WORDS = 2 };
    int reserved[UNUSED_WORDS];
    os_taskq_post_type(update_name, UPDATE_WRITE, UNUSED_WORDS, reserved);
    semaphore_wait(&updater.session->ready, 0);
    return 0;
}
