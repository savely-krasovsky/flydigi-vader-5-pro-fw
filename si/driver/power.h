#ifndef SI_POWER_H
#define SI_POWER_H

#include "base/list.h"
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

void power_start(void);
void power_reset(void);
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
