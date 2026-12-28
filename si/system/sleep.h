#ifndef SI_SLEEP_H
#define SI_SLEEP_H

#include <stdint.h>

typedef struct {
    const char *name;
    uint8_t (*idle)(void);
} IdleTarget;

#define REGISTER_LP_TARGET(target)                                                                 \
    const IdleTarget target __attribute__((section(".lp_target"), used))

void sleep_register(void);
uint32_t sleep_timeout(void *context);

#endif
