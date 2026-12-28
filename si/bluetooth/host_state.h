#ifndef SI_BLUETOOTH_HOST_STATE_H
#define SI_BLUETOOTH_HOST_STATE_H

#include "bluetooth/transport.h"

typedef struct {
    HciHost *driver;
    uint8_t pending;
    uint8_t ready;
    uint8_t control;
} HostState;

extern HostState host_state;

#endif
