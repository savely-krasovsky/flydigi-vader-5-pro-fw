#include "storage/update.h"
#include "driver/p33.h"
#include "reconstruction/ram.h"
#include "system/heap.h"
#include "system/message.h"
#include "system/task_config.h"
#include "system/task_timer.h"

int update_ack(int error)
{
    controller.update_ready = 1;
    controller.update_result = error;
    controller.update_chunks++;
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
#pragma code_seg(".text.update_cancel")

void update_cancel(void)
{
    if (controller.update) {
        free(controller.update);
        controller.update = NULL;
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
        controller.update_status = 1;
        if (controller.update) {
            controller.update->complete = update_complete;
            task_post(update_name, UPDATE_COMMIT, 0, NULL);
        }
    } else {
        controller.update_status = 2;
        update_abort();
    }
    return 0;
}

#pragma code_seg()
