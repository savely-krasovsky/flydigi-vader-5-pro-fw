#ifndef SI_POWER_H
#define SI_POWER_H

#include "base/list.h"
#include "driver/cpu/br23/asm/power_interface.h"
#include <stddef.h>
#include <stdint.h>

#define POWER_FOREVER (UINT32_MAX - 1)

typedef struct {
    uint32_t oscillator_hz, startup_us;
    uint8_t flags, source, delay_scale;
    uint8_t vddiom, vddiow, weak_level;
} PowerConfig;

void power_start(const PowerConfig *config);

typedef struct low_power_operation PowerOps;

/* The board's part of a sleep and of the way down to it. */
void power_set_board(void (*enter)(unsigned stage), void (*exit)(uint32_t usec),
                     void (*power_off)(void));

/* SI drives the internal DCDC through P33. Soundbox power_set_mode uses a GPIO. */
void br23_set_regulator_mode(uint8_t mode);

void power_reset(void);
uint32_t power_timeout(ListHead *head);
void power_sleep(void);
void power_request_sleep(void);

#endif
