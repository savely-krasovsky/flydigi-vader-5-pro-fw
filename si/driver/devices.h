#ifndef SI_DEVICES_H
#define SI_DEVICES_H

#include "driver/device.h"

#define REGISTER_DEVICE(node) const DeviceNode node __attribute__((section(".device"), used))

extern const DeviceNode devices[], devices_end[];

#endif
