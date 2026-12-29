#ifndef SI_SCSI_H
#define SI_SCSI_H

#include "kernel/semaphore.h"
#include "usb/device.h"

typedef union {
    UsbDevice *device;
    Semaphore *stopped;
} MassPayload;

void mass_execute(const MassPayload *payload);

#endif
