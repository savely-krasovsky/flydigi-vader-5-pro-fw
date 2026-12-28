#include "system/application.h"
#include "kernel/heap.h"
#include "driver/p33.h"
#include "kernel/queue.h"
#include "kernel/semaphore.h"
#include "kernel/task_config.h"
#include "system/app_state.h"
#include "system/apps.h"
#include <string.h>

AppRegistry app_state;

enum { NO_APP = -22 };

ListHead active_apps = {&active_apps, &active_apps};

static Application *application_from_link(ListHead *link)
{
    return (Application *)((char *)link - offsetof(Application, link));
}

Application *current_app(void)
{
    ListHead *first = active_apps.next;
    return first == &active_apps ? NULL : application_from_link(first);
}

static Application *lookup(const Intent *intent, unsigned action)
{
    for (Application *app = applications; app < applications_end; app++) {
        if (intent->name ? !strcmp(app->name, intent->name) : (app->action & action & ~0xfffu) != 0)
            return app;
    }
    return NULL;
}

static int change_app(const Intent *intent)
{
    Application *current = current_app();
    Application *next;
    if (intent->action == ACTION_BACK) {
        if (!current)
            return NO_APP;
        list_unlink(&current->link);
        current->ops->transition(current, APP_STOP, NULL);
        current->ops->transition(current, APP_DESTROY, NULL);
        current->state = APP_DESTROY;
        ListHead *first = active_apps.next;
        if (first == &active_apps)
            return 0;
        next = application_from_link(first);
    } else if (intent->action == ACTION_STOP) {
        current->ops->transition(current, APP_STOP, NULL);
        current->state = APP_STOP;
        return 0;
    } else {
        next = lookup(intent, intent->action);
        if (!next)
            return NO_APP;
        if (current == next)
            return current->ops->transition(current, APP_START, intent);
        if (current) {
            int result = current->ops->transition(current, APP_PAUSE, intent);
            if (result)
                return result;
            current->state = APP_PAUSE;
        }
    }

    int result = 0;
    if (next->state == APP_DESTROY)
        result = next->ops->transition(next, APP_CREATE, NULL);
    else if (next->state == APP_PAUSE) {
        result = next->ops->transition(next, APP_RESUME, NULL);
        next->state = APP_START;
    }
    if (!result && intent->action != ACTION_BACK)
        result = next->ops->transition(next, APP_START, intent);
    if (!result) {
        next->state = APP_START;
        list_unlink(&next->link);
        ListHead *first = active_apps.next;
        first->previous = &next->link;
        next->link.next = first;
        next->link.previous = &active_apps;
        active_apps.next = &next->link;
    } else if (current) {
        current->ops->transition(current, APP_RESUME, NULL);
        current->state = APP_START;
    }
    return result;
}

int application_switch(const Intent *intent)
{
    mutex_lock(&app_state.lock, 0);
    int result = change_app(intent);
    mutex_unlock(&app_state.lock);
    return result;
}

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
    if (!strcmp(task_current_name(), core_name)) {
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
    while ((status = task_post(core_name, APP_MESSAGE | app_state.sequence, 4, args)) ==
           MESSAGE_FULL)
        task_delay(1);
    if (status == MESSAGE_OK) {
        while (semaphore_wait(done, APP_TIMEOUT) != WAIT_OK) {
            if (task_cancel(core_name, APP_MESSAGE | app_state.sequence) == MESSAGE_OK ||
                semaphore_wait(done, 0) == WAIT_OK)
                break;
        }
        free(done);
    }
    app_state.sequence++;
}

void application_start(void)
{
    active_apps.previous = active_apps.next = &active_apps;
    mutex_create(&app_state.lock);
    for (Application *app = applications; app < applications_end; app++)
        app->link.previous = app->link.next = &app->link;
    event_register(0, application_event);
    Intent intent;
    intent.data = NULL;
    intent.extra = 0;
    intent.name = dongle_name;
    intent.action = ACTION_DONGLE;
    submit(&intent);
}
