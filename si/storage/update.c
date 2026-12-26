#include "storage/update.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include "storage/update_flash.h"
#include "system/message.h"
#include "system/task.h"

/* The update client and acknowledgement wait share one section. The
 * directory accessors and the worker are separate flash services. */
#pragma code_seg(".text.update.client")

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
            task_post(catalog.update_name, UPDATE_START, 0, NULL);
            semaphore_wait(&controller.update->ready, 0);
            return 0;
        }
        case UPDATE_DATA:
            return update_write_chunk(data, length);
        case UPDATE_END: {
            Update *session = controller.update;
            if (session) {
                session->begin_check = NULL;
                session->compute = update_crc;
                session->verified = update_checked;
                task_post(catalog.update_name, UPDATE_VERIFY, 0, NULL);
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
