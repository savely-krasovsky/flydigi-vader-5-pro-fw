#ifndef SI_POWER_STATE_H
#define SI_POWER_STATE_H

#include "base/list.h"
#include "driver/power.h"
#include "cpu/br23/power_io.h"
#include <stddef.h>
#include <stdint.h>

/* The clocks that JL_P33->PMU_CON keeps running in standby. */
enum { KEEP_CLOCKS = 1u << 10 | 1u << 15 };

typedef struct {
    ListHead link;
    void *context;
    const PowerOps *ops;
} PowerClient;

_Static_assert(sizeof(PowerClient) == 16 && offsetof(PowerClient, link) == 0 &&
                   offsetof(PowerClient, context) == 8 && offsetof(PowerClient, ops) == 12,
               "power client");

/* The two lists have separate roles. The scheduler registers in the
 * second list and may veto sleep even when the first list is idle. */
typedef struct {
    ListHead clients;
    uint32_t client_duration;
    ListHead system;
    uint32_t duration;
    uint8_t mode, before_overhead[3];
    uint32_t overhead;
    uint32_t preparation;
    uint32_t minimum;
    uint32_t overhead_us;
    uint8_t suspended, reset_on_wake;
    uint8_t defer_sleep, before_flags;
    uint8_t flags, off_mode;
    uint8_t before_delay[7];
    uint8_t delay_scale;
    uint8_t before_source[2];
    uint8_t source, active_source;
    uint8_t sleep_clock, before_shunt;
    uint8_t shunt, weak_level, before_saved[2];
    SavedPeripherals saved;
    uint8_t before_rate[112];
    uint32_t frequency, oscillator_hz, startup_us;
    uint8_t before_stabilization[4];
    uint8_t stabilization[7];
    void (*enter)(unsigned stage);
    void (*exit)(uint32_t usec);
    uint8_t before_power_off[8];
    void (*power_off)(void);
} PowerState;

_Static_assert(offsetof(PowerState, system) == 12 && offsetof(PowerState, suspended) == 44 &&
                   offsetof(PowerState, defer_sleep) == 46 && offsetof(PowerState, flags) == 48,
               "power state");
_Static_assert(offsetof(PowerState, delay_scale) == 57 && offsetof(PowerState, source) == 60 &&
                   offsetof(PowerState, sleep_clock) == 62 &&
                   offsetof(PowerState, weak_level) == 65,
               "sleep supplies");
_Static_assert(offsetof(PowerState, saved) == 68, "power backup");
_Static_assert(offsetof(PowerState, frequency) == 328 &&
                   offsetof(PowerState, oscillator_hz) == 332 &&
                   offsetof(PowerState, startup_us) == 336 &&
                   offsetof(PowerState, stabilization) == 344 &&
                   offsetof(PowerState, enter) == 352 && offsetof(PowerState, power_off) == 368 &&
                   sizeof(PowerState) == 372,
               "sleep timing");

extern PowerState low_power_hdl;

#endif
