#ifndef SI_DEVICES_H
#define SI_DEVICES_H

#include "system/device.h"

enum { DEVICE_CHARGER, DEVICE_COUNT };
extern const DeviceNode devices[DEVICE_COUNT];
extern const DeviceNode devices_end[];

#endif
