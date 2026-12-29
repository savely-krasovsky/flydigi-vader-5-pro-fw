#ifndef SI_SLEEP_H
#define SI_SLEEP_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    const char *name;
    uint8_t (*idle)(void);
} IdleTarget;

#define REGISTER_IDLE_TARGET(target)                                                               \
    const IdleTarget target __attribute__((section(".lp_target"), used))

/* All of REGISTER_IDLE_TARGET, from image.ld. */
extern const IdleTarget targets[], idle_targets_end[];

void sleep_register(void);
uint32_t sleep_timeout(void *context);

#endif
