#ifndef SI_APPS_H
#define SI_APPS_H

#include "system/application.h"

enum { APPLICATION_COUNT = 2 };
extern Application applications[APPLICATION_COUNT];
extern const char dongle_name[];

int dongle_transition(Application *app, AppState state, const Intent *intent);

#endif
