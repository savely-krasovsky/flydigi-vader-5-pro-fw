#ifndef SI_DEVICE_H
#define SI_DEVICE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct Device Device;
typedef struct DeviceNode DeviceNode;

typedef struct {
    bool (*online)(const DeviceNode *node);
    int (*init)(const DeviceNode *node, const void *config);
    int (*open)(const char *name, Device **result, void *argument);
    int (*read)(Device *device, void *buffer, unsigned length, uint32_t offset);
    int (*write)(Device *device, const void *buffer, unsigned length, uint32_t offset);
    int (*seek)(Device *device, uint32_t offset, int origin);
    int (*control)(Device *device, unsigned command, uint32_t value);
    int (*close)(Device *device);
} DeviceOps;

struct DeviceNode {
    const char *name;
    const DeviceOps *ops;
    const void *config;
};

struct Device {
    volatile unsigned references;
    void *context;
    const DeviceOps *ops;
    void *platform, *driver;
};

_Static_assert(sizeof(DeviceNode) == 12 && offsetof(DeviceNode, config) == 8, "device node");
_Static_assert(sizeof(DeviceOps) == 32 && offsetof(DeviceOps, open) == 8 &&
                   offsetof(DeviceOps, read) == 12 && offsetof(DeviceOps, control) == 24 &&
                   offsetof(DeviceOps, close) == 28,
               "device operations");
_Static_assert(sizeof(Device) == 20 && offsetof(Device, references) == 0 &&
                   offsetof(Device, ops) == 8,
               "device handle");

void devices_start(void);
unsigned device_name_compare(const char *name, const char *pattern);
Device *device_open(const char *name, void *argument);
int device_read(Device *device, void *buffer, uint32_t offset, unsigned length);
int device_write(Device *device, const void *buffer, uint32_t offset, unsigned length);
int device_control(Device *device, unsigned command, uint32_t value);
int device_close(Device *device);

#endif
