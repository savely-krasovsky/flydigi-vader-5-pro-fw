#ifndef SI_APPS_H
#define SI_APPS_H

#include "system/application.h"

#define REGISTER_APPLICATION(name) static Application name __attribute__((section(".app"), used))

extern Application applications[], applications_end[];

/* The product selects its first application once the registry is ready. */
void app_main(void);

/* The application that runs, or NULL before the first one. */
Application *current_app(void);

#endif
