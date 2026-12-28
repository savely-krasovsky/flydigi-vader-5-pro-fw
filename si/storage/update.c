#include "storage/update.h"
#include "kernel/message.h"
#include "kernel/task.h"
#include "kernel/task_config.h"
#include "storage/update_flash.h"
#include "storage/updater.h"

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
