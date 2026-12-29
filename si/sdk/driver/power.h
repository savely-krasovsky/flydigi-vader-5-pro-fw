#ifndef SI_POWER_H
#define SI_POWER_H

#include "base/list.h"
#include <stddef.h>
#include <stdint.h>

#define POWER_FOREVER (UINT32_MAX - 1)

/* Board choices for the PMU and its low-power timers. The two VDDIO
 * supplies use different voltage scales in P3_ANA_CON5. */
enum { SYSTEM_SLEEP = 1u << 2 };
enum { RC_OSCILLATOR = 0, LOW_SPEED_XTAL = 1, SYSTEM_XTAL = 2 };
enum { VDDIOM_3400_MV = 6, VDDIOW_2800_MV = 2 };

typedef struct {
    uint32_t oscillator_hz, startup_us;
    uint8_t flags, source, delay_scale;
    uint8_t vddiom, vddiow, weak_level;
} PowerConfig;

void power_start(const PowerConfig *config);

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

_Static_assert(sizeof(PowerOps) == 36 && offsetof(PowerOps, resume) == 16, "power operations");

/* The board's part of a sleep and of the way down to it. */
void power_set_board(void (*enter)(unsigned stage), void (*exit)(uint32_t usec),
                     void (*power_off)(void));

/* A client of the radio lets power_request_sleep run the low-power timer. One
 * of the system decides about power_sleep. Without memory both reset. */
ListHead *power_add_client(void *context, const PowerOps *ops);
ListHead *power_add_system_client(void *context, const PowerOps *ops);

/* The clock chosen for the next sleep, and the one the board sleeps on. */
uint8_t power_source(void);
void power_set_source(uint8_t source);
uint8_t power_sleep_clock(void);

void power_reset(void);
void watchdog_command(uint8_t mask);
void watchdog_feed(void);
void watchdog_set(uint8_t value);
uint32_t power_timeout(ListHead *head);
void power_sleep(void);
void power_request_sleep(void);
void power_cancel_sleep(void);

#endif
