#ifndef SI_APPLICATION_H
#define SI_APPLICATION_H

#include "base/list.h"
#include "kernel/message.h"
#include "system/event.h"

enum { ACTION_DONGLE = 1, ACTION_IDLE = 2, ACTION_BACK = 0x0a1b2c00, ACTION_STOP = 0x0a1b2c01 };

typedef enum { APP_CREATE, APP_START, APP_PAUSE, APP_RESUME, APP_STOP, APP_DESTROY } AppState;

typedef struct {
    const char *name;
    unsigned action;
    const char *data;
    unsigned extra;
} Intent;

typedef struct Application Application;
typedef struct {
    int (*transition)(Application *app, AppState state, const Intent *intent);
    int (*event)(Application *app, SystemEvent *event);
} ApplicationOps;

struct Application {
    uint8_t state;
    unsigned action;
    const char *data, *name;
    ListHead link;
    void *context;
    const ApplicationOps *ops;
};

_Static_assert(sizeof(Intent) == 16 && offsetof(Intent, action) == 4, "application intent");
_Static_assert(sizeof(ApplicationOps) == 8 && sizeof(Application) == 32 &&
                   offsetof(Application, link) == 16 && offsetof(Application, ops) == 28,
               "application registry");

void application_start(void);
void application_submit(const Intent *intent);
void application_message(const Message *message);
int application_switch(const Intent *intent);

#endif
