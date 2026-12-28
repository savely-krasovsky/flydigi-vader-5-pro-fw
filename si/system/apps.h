#ifndef SI_APPS_H
#define SI_APPS_H

#include "system/application.h"

#define REGISTER_APPLICATION(name) static Application name __attribute__((section(".app"), used))

extern Application applications[], applications_end[];
extern ListHead active_apps;
extern const char dongle_name[];

static inline Application *application_from_link(ListHead *link)
{
    return (Application *)((char *)link - offsetof(Application, link));
}

static inline Application *current_app(void)
{
    ListHead *first = active_apps.next;
    return first == &active_apps ? NULL : application_from_link(first);
}

int dongle_transition(Application *app, AppState state, const Intent *intent);

#endif
