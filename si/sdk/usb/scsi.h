#ifndef SI_SCSI_H
#define SI_SCSI_H

#include "system/os/os_api.h"
#include "usb/device.h"

typedef union {
    UsbDevice *device;
    OS_SEM *stopped;
} MassPayload;

void mass_execute(const MassPayload *payload);

#endif
