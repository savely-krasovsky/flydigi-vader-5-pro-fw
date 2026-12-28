#include "system/application.h"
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
