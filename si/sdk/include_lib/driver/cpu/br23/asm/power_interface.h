#ifndef SI_BR23_POWER_INTERFACE_H
#define SI_BR23_POWER_INTERFACE_H

#include <stdint.h>

void power_set_wvdd(uint8_t level);

struct low_power_operation {
    const char *name;
    uint32_t (*get_timeout)(void *context);
    void (*suspend_probe)(void *context);
    void (*suspend_post)(void *context, uint32_t usec);
    void (*resume)(void *context, uint32_t usec);
    void (*resume_post)(void *context, uint32_t usec);
    void (*off_probe)(void *context);
    void (*off_post)(void *context, uint32_t usec);
    void (*on)(void *context);
};

#endif
