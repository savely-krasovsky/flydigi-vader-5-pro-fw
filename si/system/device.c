#include "system/device.h"
#include "driver/devices.h"
#include "driver/p33.h"
#include "system/interrupt.h"

void devices_start(void)
{
    for (const DeviceNode *node = devices; node < devices_end; node++) {
        if (node->ops && node->ops->init && node->ops->init(node, node->config))
            p33_reset();
    }
}

/* Both wildcards consume one character on either side of the comparison.
 * A mismatch returns the one-based position of the first different byte. */
unsigned device_name_compare(const char *name, const char *pattern)
{
    for (unsigned i = 0; i < UINT32_MAX; ++i) {
        char a = name[i], b = pattern[i];
        if (!a) {
            if (!b)
                return 0;
        } else if (b && (a == b || b == '?' || b == '*' || a == '?' || a == '*'))
            continue;
        return i + 1;
    }
    return 0;
}

static void device_acquire(Device *device)
{
    critical_enter();
    device->references++;
    interrupt_unlock();
}

Device *device_open(const char *name, void *argument)
{
    Device *device;
    for (const DeviceNode *node = devices; node < devices_end; node++) {
        if (device_name_compare(node->name, name))
            continue;
        if (node->ops->open(name, &device, argument))
            return NULL;
        device->ops = node->ops;
        device_acquire(device);
        return device;
    }
    return NULL;
}

int device_control(Device *device, unsigned command, uint32_t value)
{
    enum { INVALID = -22 };
    return device->ops->control ? device->ops->control(device, command, value) : INVALID;
}

int device_read(Device *device, void *buffer, uint32_t offset, unsigned length)
{
    return device->ops->read ? device->ops->read(device, buffer, length, offset) : 0;
}

int device_write(Device *device, const void *buffer, uint32_t offset, unsigned length)
{
    return device->ops->write ? device->ops->write(device, buffer, length, offset) : 0;
}

int device_close(Device *device)
{
    critical_enter();
    unsigned remaining = --device->references;
    interrupt_unlock();
    if (!remaining && device->ops->close)
        return device->ops->close(device);
    return 0;
}
