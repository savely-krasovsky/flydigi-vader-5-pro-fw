#ifndef SI_SYSTEM_APP_STATE_H
#define SI_SYSTEM_APP_STATE_H

#include "base/list.h"
#include "system/os/os_api.h"

typedef struct {
    uint16_t sequence;
    OS_MUTEX lock;
} AppRegistry;

extern AppRegistry app_state;
/* The one that runs comes first. */
extern ListHead active_apps;

#endif
