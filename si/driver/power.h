#ifndef SI_POWER_H
#define SI_POWER_H

#include "base/list.h"
#include "driver/power_io.h"
#include <stddef.h>
#include <stdint.h>

#define POWER_FOREVER (UINT32_MAX - 1)

typedef struct {
    const char *name;
    uint32_t (*timeout)(void *context);
    void (*prepare)(void *context);
    void (*suspend)(void *context, uint32_t usec);
    void (*resume)(void *context, uint32_t usec);
    void (*finish)(void *context, uint32_t usec);
    void (*prepare_off)(void *context);
    void (*power_off)(void *context, uint32_t usec);
    void (*power_on)(void *context);
} PowerOps;

typedef struct {
    ListHead link;
    void *context;
    const PowerOps *ops;
} PowerClient;

_Static_assert(sizeof(PowerOps) == 36 && offsetof(PowerOps, resume) == 16, "power operations");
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

extern PowerState power;

void power_start(void);
void power_reset(void);
ListHead *power_client_register(ListHead *head, void *context, const PowerOps *ops);
void watchdog_command(uint8_t mask);
void watchdog_feed(void);
void watchdog_set(uint8_t value);
uint32_t power_timeout(ListHead *head);
void power_suspend(ListHead *head, uint32_t usec);
void power_resume_clients(uint32_t usec);
void power_resume(uint32_t usec);
void power_sleep(void);
void power_request_sleep(void);
void power_cancel_sleep(void);

#endif
