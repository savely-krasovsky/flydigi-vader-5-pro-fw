#ifndef SI_BLUETOOTH_HOST_STATE_H
#define SI_BLUETOOTH_HOST_STATE_H

#include "kernel/buffer.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    void *memory;
    BufferPool *events;
    uint8_t state, command;
} HciHost;

_Static_assert(sizeof(HciHost) == 12 && offsetof(HciHost, command) == 9, "HCI host");

typedef struct {
    HciHost *driver;
    uint8_t pending;
    uint8_t ready;
    uint8_t control;
} HostState;

extern HostState host_state;

#endif
