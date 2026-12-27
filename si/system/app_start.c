#include "system/application.h"
#include "reconstruction/catalog.h"
#include "driver/p33.h"
#include "reconstruction/ram.h"
#include "system/apps.h"
#include "system/heap.h"
#include "system/task_config.h"
#include <string.h>

enum { APP_REQUEST = 32, APP_TIMEOUT = 200, APP_MESSAGE = 0x400000 };

static void application_event(SystemEvent *event, void *context)
{
    (void)context;
    Application *app = current_app();
    if (app && app->ops->event)
        app->ops->event(app, event);
}

void application_message(const Message *message)
{
    const uint32_t *args = message->arguments;
    if (args[0] == APP_REQUEST) {
        const Intent *intent = (const Intent *)args[1];
        int status = application_switch(intent);
        int *result = (int *)args[3];
        *result = status;
        semaphore_post((Semaphore *)args[2]);
    }
}

/* The caller owns the intent and result until app_core has processed
 * the request or removed it from the queue. */
static void submit(const Intent *intent)
{
    int result = -MESSAGE_NO_TASK;
    if (!strcmp(task_current_name(), catalog.core_name)) {
        application_switch(intent);
        return;
    }
    Semaphore *done = malloc(sizeof *done);
    if (!done)
        p33_reset();
    semaphore_create(done, 0);
    /* The SDK reserves five words but only posts the first four. */
    uint32_t args[5];
    args[0] = APP_REQUEST;
    args[1] = (uintptr_t)intent;
    args[2] = (uintptr_t)done;
    args[3] = (uintptr_t)&result;
    MessageResult status;
    while ((status = task_post(catalog.core_name, APP_MESSAGE | controller.app_sequence, 4,
                               args)) == MESSAGE_FULL)
        task_delay(1);
    if (status == MESSAGE_OK) {
        while (semaphore_wait(done, APP_TIMEOUT) != WAIT_OK) {
            if (task_cancel(catalog.core_name, APP_MESSAGE | controller.app_sequence) ==
                    MESSAGE_OK ||
                semaphore_wait(done, 0) == WAIT_OK)
                break;
        }
        free(done);
    }
    controller.app_sequence++;
}

void application_start(void)
{
    active_apps.previous = active_apps.next = &active_apps;
    mutex_create(&controller.app_lock);
    for (Application *app = applications; app < applications_end; app++)
        app->link.previous = app->link.next = &app->link;
    event_register(0, application_event);
    Intent intent;
    intent.data = NULL;
    intent.extra = 0;
    intent.name = catalog.dongle_name;
    intent.action = ACTION_DONGLE;
    submit(&intent);
}
