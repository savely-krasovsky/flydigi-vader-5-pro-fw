#include "bluetooth/controller.h"
#include "system/message.h"
#include "system/task_config.h"

volatile uint8_t controller_pending;

/* These workers share the existing btctrler task. The first registration
 * and last removal therefore require no RTOS task creation or deletion. */
static int controller_start(WorkerDispatch run, unsigned id)
{
    (void)run;
    (void)id;
    return 0;
}

static int controller_stop(unsigned id)
{
    (void)id;
    return 0;
}

static int controller_wait(unsigned id, uint8_t delay)
{
    (void)id;
    (void)delay;
    controller_pending = 0;
    return 0;
}

static int controller_wake(void)
{
    controller_pending = 1;
    task_post(controller_name, 255, 0, NULL);
    return 0;
}

WorkerGroup controller_workers = {
    .start = controller_start,
    .stop = controller_stop,
    .wait = controller_wait,
    .wake = controller_wake,
};
