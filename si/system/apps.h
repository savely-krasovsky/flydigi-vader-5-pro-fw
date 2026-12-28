#ifndef SI_APPS_H
#define SI_APPS_H

#include "system/application.h"

#define REGISTER_APPLICATION(name) static Application name __attribute__((section(".app"), used))

extern Application applications[], applications_end[];
extern const char dongle_name[];

/* The application that runs, or NULL before the first one. */
Application *current_app(void);

int dongle_transition(Application *app, AppState state, const Intent *intent);

#endif
