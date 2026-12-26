#include "system/application.h"
#include "driver/p33.h"
#include "reconstruction/ram.h"
#include "system/apps.h"
#include "system/heap.h"
#include "system/task_config.h"
#include <string.h>

enum { APP_REQUEST = 32, APP_TIMEOUT = 200, APP_MESSAGE = 0x400000, NO_APP = -22 };

static ListHead active_apps = {&active_apps, &active_apps};

static Application *current_app(void)
{
    ListHead *first = active_apps.next;
    return first == &active_apps ? NULL
                                 : (Application *)((char *)first - offsetof(Application, link));
}

static void application_event(SystemEvent *event, void *context)
{
    (void)context;
    Application *app = current_app();
    if (app && app->ops->event)
        app->ops->event(app, event);
}

static Application *lookup(const Intent *intent)
{
    for (Application *app = applications; app < applications + APPLICATION_COUNT; app++) {
        if (intent->name ? !strcmp(app->name, intent->name)
                         : (app->action & intent->action & ~0xfffu) != 0)
            return app;
    }
    return NULL;
}

static int activate_app(Application *next, const Intent *intent)
{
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
        next->link.next = active_apps.next;
        next->link.previous = &active_apps;
        active_apps.next->previous = &next->link;
        active_apps.next = &next->link;
    }
    return result;
}

static int change_app(const Intent *intent)
{
    Application *current = current_app();
    if (intent->action == ACTION_BACK) {
        if (!current)
            return NO_APP;
        list_unlink(&current->link);
        current->ops->transition(current, APP_STOP, NULL);
        current->ops->transition(current, APP_DESTROY, NULL);
        current->state = APP_DESTROY;
        Application *previous = current_app();
        if (!previous)
            return 0;
        int result = activate_app(previous, intent);
        if (result) {
            current->ops->transition(current, APP_RESUME, NULL);
            current->state = APP_START;
        }
        return result;
    }
    if (intent->action == ACTION_STOP) {
        current->ops->transition(current, APP_STOP, NULL);
        current->state = APP_STOP;
        return 0;
    }

    Application *next = lookup(intent);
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
    int result = activate_app(next, intent);
    if (result && current) {
        current->ops->transition(current, APP_RESUME, NULL);
        current->state = APP_START;
    }
    return result;
}

int application_switch(const Intent *intent)
{
    mutex_lock(&controller.app_lock, 0);
    int result = change_app(intent);
    mutex_unlock(&controller.app_lock);
    return result;
}

void application_message(const Message *message)
{
    const uint32_t *args = message->arguments;
    if (args[0] == APP_REQUEST) {
        const Intent *intent = (const Intent *)args[1];
        int *result = (int *)args[3];
        *result = application_switch(intent);
        semaphore_post((Semaphore *)args[2]);
    }
}

/* The caller owns the intent and result until app_core has processed
 * the request or removed it from the queue. */
static void submit(const Intent *intent)
{
    if (!strcmp(task_current_name(), core_name)) {
        application_switch(intent);
        return;
    }
    int result = -MESSAGE_NO_TASK;
    Semaphore *done = malloc(sizeof *done);
    if (!done)
        p33_reset();
    semaphore_create(done, 0);
    uint32_t args[] = {APP_REQUEST, (uintptr_t)intent, (uintptr_t)done, (uintptr_t)&result};
    unsigned type = APP_MESSAGE | controller.app_sequence;
    MessageResult status;
    while ((status = task_post(core_name, type, 4, args)) == MESSAGE_FULL)
        task_delay(1);
    if (status == MESSAGE_OK) {
        while (semaphore_wait(done, APP_TIMEOUT) != WAIT_OK) {
            if (task_cancel(core_name, type) == MESSAGE_OK || semaphore_wait(done, 0) == WAIT_OK)
                break;
        }
        free(done);
    }
    controller.app_sequence++;
}

void application_start(void)
{
    active_apps.next = active_apps.previous = &active_apps;
    mutex_create(&controller.app_lock);
    for (Application *app = applications; app < applications + APPLICATION_COUNT; app++)
        app->link.next = app->link.previous = &app->link;
    event_register(0, application_event);
    Intent intent = {.name = dongle_name, .action = ACTION_DONGLE};
    submit(&intent);
}
