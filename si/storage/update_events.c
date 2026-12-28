#include "driver/p33.h"
#include "kernel/heap.h"
#include "kernel/message.h"
#include "kernel/task_config.h"
#include "kernel/task_timer.h"
#include "storage/update.h"
#include "storage/updater.h"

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
