#ifndef SI_TIMER_H
#define SI_TIMER_H

#include <stddef.h>
#include <stdint.h>

enum { HIGH_TICK_MS = 2, TICK_MS = 10 };

typedef void (*TimerCallback)(void *argument);

typedef struct {
    TimerCallback callback;
    void *argument;
    uint32_t interval, deadline;
} StaticTimer;

_Static_assert(sizeof(StaticTimer) == 16 && offsetof(StaticTimer, deadline) == 12,
               "BR23 static timer");

#define SYS_HI_TIMER_ADD(fn, arg, ms)                                                              \
    static StaticTimer hi_timer_##fn __attribute__((section(".hi_timer"), used)) = {               \
        .callback = (fn),                                                                          \
        .argument = (arg),                                                                         \
        .interval = (ms),                                                                          \
    }

/* Both queues run on Timer1. Only priority 1 prevents sleep. */
uint16_t usr_timer_add(void *argument, TimerCallback callback, uint32_t ms, uint8_t priority);
/* SI can reuse the same ID in both queues. usr_timer_del cancels priority 1,
 * timer_user_cancel cancels priority 0. */
void usr_timer_del(uint16_t id);
void timer_user_cancel(uint16_t id);

uint32_t timer_high_add(void *argument, TimerCallback callback, uint32_t ms, unsigned once);
uint8_t timer_high_idle(void);

#endif
