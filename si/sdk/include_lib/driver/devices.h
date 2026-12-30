#ifndef SI_DEVICES_H
#define SI_DEVICES_H

#include "system/device/device.h"
#include <stddef.h>

_Static_assert(sizeof(struct dev_node) == 12 && offsetof(struct dev_node, priv_data) == 8,
               "device node");
_Static_assert(sizeof(struct device_operations) == 32 &&
                   offsetof(struct device_operations, open) == 8 &&
                   offsetof(struct device_operations, read) == 12 &&
                   offsetof(struct device_operations, ioctl) == 24 &&
                   offsetof(struct device_operations, close) == 28,
               "device operations");
_Static_assert(sizeof(struct device) == 20 && offsetof(struct device, ref) == 0 &&
                   offsetof(struct device, ops) == 8,
               "device handle");

extern const struct dev_node device_node_begin[], device_node_end[];
void devices_start(void);

#endif
