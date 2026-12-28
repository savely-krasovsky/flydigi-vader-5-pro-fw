#include "system/application.h"
#include "driver/p33.h"
#include "kernel/heap.h"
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

/* These bits mean something to the application only and do not select one. */
#define LOCAL_ACTIONS 0xfffu

static Application *lookup(const Intent *intent, unsigned action)
{
    for (Application *app = applications; app < applications_end; app++) {
        if (intent->name ? !strcmp(app->name, intent->name)
                         : (app->action & action & ~LOCAL_ACTIONS) != 0)
            return app;
    }
    return NULL;
}

static void destroy_app(Application *app)
{
    list_unlink(&app->link);
    app->ops->transition(app, APP_STOP, NULL);
    app->ops->transition(app, APP_DESTROY, NULL);
    app->state = APP_DESTROY;
}

/* Create or resume an application that does not run, and start it if there is
 * an intent for it. */
static int run_app(Application *app, const Intent *intent)
{
    int result = 0;
    if (app->state == APP_DESTROY)
        result = app->ops->transition(app, APP_CREATE, NULL);
    else if (app->state == APP_PAUSE) {
        result = app->ops->transition(app, APP_RESUME, NULL);
        app->state = APP_START;
    }
    if (!result && intent)
        result = app->ops->transition(app, APP_START, intent);
    if (!result)
        app->state = APP_START;
    return result;
}

static void move_to_front(Application *app)
{
    list_unlink(&app->link);
    ListHead *first = active_apps.next;
    first->previous = &app->link;
    app->link.next = first;
    app->link.previous = &active_apps;
    active_apps.next = &app->link;
}

static int change_app(const Intent *intent)
{
    Application *current = current_app();
    Application *next;
    if (intent->action == ACTION_BACK) {
        if (!current)
            return NO_APP;
        destroy_app(current);
        next = current_app();
        if (!next)
            return 0;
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

    int result = run_app(next, intent->action == ACTION_BACK ? NULL : intent);
    if (!result) {
        move_to_front(next);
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

enum { APP_REQUEST = 32, APP_TIMEOUT_TICKS = 200, APP_MESSAGE = 0x400000 };

/* The arguments of a request. */
enum { REQUEST_KIND, REQUEST_INTENT, REQUEST_DONE, REQUEST_RESULT, REQUEST_WORDS };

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
    if (args[REQUEST_KIND] == APP_REQUEST) {
        const Intent *intent = (const Intent *)args[REQUEST_INTENT];
        int status = application_switch(intent);
        int *result = (int *)args[REQUEST_RESULT];
        *result = status;
        semaphore_post((Semaphore *)args[REQUEST_DONE]);
    }
}

/* The intent and the result are on the stack here, so wait until app_core has
 * handled the request, or take it back. */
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
    const uint32_t args[REQUEST_WORDS] = {
        [REQUEST_KIND] = APP_REQUEST,
        [REQUEST_INTENT] = (uintptr_t)intent,
        [REQUEST_DONE] = (uintptr_t)done,
        [REQUEST_RESULT] = (uintptr_t)&result,
    };
    MessageResult status;
    while ((status = task_post(core_name, APP_MESSAGE | app_state.sequence, REQUEST_WORDS, args)) ==
           MESSAGE_FULL)
        task_delay(1);
    if (status == MESSAGE_OK) {
        while (semaphore_wait(done, APP_TIMEOUT_TICKS) != WAIT_OK) {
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
