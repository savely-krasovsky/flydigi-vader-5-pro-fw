#include "system/application.h"
#include "driver/cpu/br23/asm/power_interface.h"
#include "kernel/heap.h"
#include "kernel/queue.h"
#include "kernel/semaphore.h"
#include "kernel/task_config.h"
#include "system/app_state.h"
#include "system/os/os_api.h"
#include <string.h>

AppRegistry app_state;

enum { NO_APP = -22 };

ListHead active_apps = {&active_apps, &active_apps};

static struct application *application_from_link(ListHead *link)
{
    return (struct application *)((char *)link - offsetof(struct application, entry));
}

struct application *get_current_app(void)
{
    ListHead *first = active_apps.next;
    return first == &active_apps ? NULL : application_from_link(first);
}

static struct application *lookup(const struct intent *intent, unsigned action)
{
    for (struct application *app = app_begin; app < app_end; app++) {
        if (intent->name ? !strcmp(app->name, intent->name)
                         : (app->action & action & ACTION_CLASS_MASK) != 0)
            return app;
    }
    return NULL;
}

static void destroy_app(struct application *app)
{
    list_unlink(&app->entry);
    app->ops->state_machine(app, APP_STA_STOP, NULL);
    app->ops->state_machine(app, APP_STA_DESTROY, NULL);
    app->state = APP_STA_DESTROY;
}

/* Create or resume an application that does not run, and start it if there is
 * an intent for it. */
static int run_app(struct application *app, struct intent *intent)
{
    int result = 0;
    if (app->state == APP_STA_DESTROY)
        result = app->ops->state_machine(app, APP_STA_CREATE, NULL);
    else if (app->state == APP_STA_PAUSE) {
        result = app->ops->state_machine(app, APP_STA_RESUME, NULL);
        app->state = APP_STA_START;
    }
    if (!result && intent)
        result = app->ops->state_machine(app, APP_STA_START, intent);
    if (!result)
        app->state = APP_STA_START;
    return result;
}

static void move_to_front(struct application *app)
{
    list_unlink(&app->entry);
    ListHead *first = active_apps.next;
    first->previous = &app->entry;
    app->entry.next = first;
    app->entry.previous = &active_apps;
    active_apps.next = &app->entry;
}

static int change_app(struct intent *intent)
{
    struct application *current = get_current_app();
    struct application *next;
    if (intent->action == ACTION_BACK) {
        if (!current)
            return NO_APP;
        destroy_app(current);
        next = get_current_app();
        if (!next)
            return 0;
    } else if (intent->action == ACTION_STOP) {
        current->ops->state_machine(current, APP_STA_STOP, NULL);
        current->state = APP_STA_STOP;
        return 0;
    } else {
        next = lookup(intent, intent->action);
        if (!next)
            return NO_APP;
        if (current == next)
            return current->ops->state_machine(current, APP_STA_START, intent);
        if (current) {
            int result = current->ops->state_machine(current, APP_STA_PAUSE, intent);
            if (result)
                return result;
            current->state = APP_STA_PAUSE;
        }
    }

    int result = run_app(next, intent->action == ACTION_BACK ? NULL : intent);
    if (!result) {
        move_to_front(next);
    } else if (current) {
        current->ops->state_machine(current, APP_STA_RESUME, NULL);
        current->state = APP_STA_START;
    }
    return result;
}

int application_switch(struct intent *intent)
{
    os_mutex_pend(&app_state.lock, 0);
    int result = change_app(intent);
    os_mutex_post(&app_state.lock);
    return result;
}

enum { APP_REQUEST = 32, APP_TIMEOUT_TICKS = 200, APP_MESSAGE = 0x400000 };

/* The arguments of a request. */
enum { REQUEST_KIND, REQUEST_INTENT, REQUEST_DONE, REQUEST_RESULT, REQUEST_WORDS };

static void application_event(SystemEvent *event, void *context)
{
    (void)context;
    struct application *app = get_current_app();
    if (app && app->ops->event_handler)
        app->ops->event_handler(app, event);
}

void application_message(const Message *message)
{
    const uint32_t *args = message->arguments;
    if (args[REQUEST_KIND] == APP_REQUEST) {
        struct intent *intent = (struct intent *)args[REQUEST_INTENT];
        int status = application_switch(intent);
        int *result = (int *)args[REQUEST_RESULT];
        *result = status;
        semaphore_post((Semaphore *)args[REQUEST_DONE]);
    }
}

/* The caller owns the intent and the result lives on this stack. Wait for
 * app_core to handle the request or take it back before returning. */
int start_app(struct intent *intent)
{
    int result = -MESSAGE_NO_TASK;
    if (!strcmp(task_current_name(), core_name))
        return application_switch(intent);
    Semaphore *done = malloc(sizeof *done);
    if (!done)
        p33_soft_reset();
    semaphore_create(done, 0);
    int args[REQUEST_WORDS] = {
        [REQUEST_KIND] = APP_REQUEST,
        [REQUEST_INTENT] = (intptr_t)intent,
        [REQUEST_DONE] = (intptr_t)done,
        [REQUEST_RESULT] = (intptr_t)&result,
    };
    MessageResult status;
    while ((status = os_taskq_post_type(core_name, APP_MESSAGE | app_state.sequence, REQUEST_WORDS,
                                        args)) == MESSAGE_FULL)
        os_time_dly(1);
    if (status == MESSAGE_OK) {
        while (semaphore_wait(done, APP_TIMEOUT_TICKS) != WAIT_OK) {
            if (task_cancel(core_name, APP_MESSAGE | app_state.sequence) == MESSAGE_OK ||
                semaphore_wait(done, 0) == WAIT_OK)
                break;
        }
        free(done);
    }
    app_state.sequence++;
    return result;
}

void app_core_init(void)
{
    active_apps.previous = active_apps.next = &active_apps;
    os_mutex_create(&app_state.lock);
    for (struct application *app = app_begin; app < app_end; app++)
        app->entry.previous = app->entry.next = &app->entry;
    event_register(0, application_event);
    app_main();
}
