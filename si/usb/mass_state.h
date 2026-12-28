#ifndef SI_USB_MASS_STATE_H
#define SI_USB_MASS_STATE_H

#include "kernel/mutex.h"
#include "usb/mass.h"
#include "usb/media.h"

typedef struct {
    MassStorage *storage;
    uint8_t running;
    MassTransfer transfer;
    Mutex lock;
} MassState;

extern MassState mass_state;

#endif
