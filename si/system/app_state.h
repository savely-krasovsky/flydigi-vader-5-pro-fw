#ifndef SI_SYSTEM_APP_STATE_H
#define SI_SYSTEM_APP_STATE_H

#include "kernel/mutex.h"

typedef struct {
    uint16_t sequence;
    Mutex lock;
} AppRegistry;

extern AppRegistry app_state;

#endif
