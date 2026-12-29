#ifndef SI_APP_CORE_H
#define SI_APP_CORE_H

#include "base/list.h"
#include "system/event.h"
#include <stddef.h>
#include <stdint.h>

enum { ACTION_BACK = 0x0a1b2c00, ACTION_STOP = 0x0a1b2c01 };
/* The low twelve bits select an operation within an application. */
#define ACTION_CLASS_MASK 0xfffff000u

enum app_state {
    APP_STA_CREATE,
    APP_STA_START,
    APP_STA_PAUSE,
    APP_STA_RESUME,
    APP_STA_STOP,
    APP_STA_DESTROY
};

struct intent {
    const char *name;
    int action;
    const char *data;
    uint32_t exdata;
};

static inline void init_intent(struct intent *intent)
{
    *intent = (struct intent){.name = NULL, .action = 0, .data = NULL, .exdata = 0};
}

struct application;

struct application_operation {
    int (*state_machine)(struct application *app, enum app_state state, struct intent *intent);
    int (*event_handler)(struct application *app, SystemEvent *event);
};

struct application {
    uint8_t state;
    int action;
    char *data;
    const char *name;
    ListHead entry;
    void *private_data;
    const struct application_operation *ops;
};

_Static_assert(sizeof(struct intent) == 16 && offsetof(struct intent, action) == 4 &&
                   offsetof(struct intent, data) == 8 && offsetof(struct intent, exdata) == 12,
               "application intent");
_Static_assert(sizeof(struct application_operation) == 8 &&
                   offsetof(struct application_operation, event_handler) == 4,
               "application operations");
_Static_assert(offsetof(SystemEvent, consumed) == 1, "SI event type and consumed flag");
_Static_assert(sizeof(struct application) == 32 && offsetof(struct application, action) == 4 &&
                   offsetof(struct application, data) == 8 &&
                   offsetof(struct application, name) == 12 &&
                   offsetof(struct application, entry) == 16 &&
                   offsetof(struct application, private_data) == 24 &&
                   offsetof(struct application, ops) == 28,
               "application registry");

#define REGISTER_APPLICATION(name)                                                                 \
    static struct application name __attribute__((section(".app"), used))

/* The product selects its first application once the registry is ready. */
void app_main(void);

/* The caller owns the intent until app_core returns the transition result. */
int start_app(struct intent *intent);
struct application *get_current_app(void);

#endif
