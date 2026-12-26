#include "reconstruction/initial.h"
#include "link/identity.h"

RuntimeState runtime = {
    .startup_slot = UINT8_MAX,
    .activity_timer = UINT8_MAX,
    .le_signal_id = 1,
    .main_version = MAIN_FALLBACK,
    .jiffies = 10,
    .high_ticks = 10,
    .timers =
        {
            .high = {&runtime.timers.high, &runtime.timers.high},
            .normal = {&runtime.timers.normal, &runtime.timers.normal},
            .user = {&runtime.timers.user, &runtime.timers.user},
        },
    .activities = {&runtime.activities, &runtime.activities},
};
