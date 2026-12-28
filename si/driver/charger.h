#ifndef SI_CHARGER_H
#define SI_CHARGER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t enabled, power_on, full_voltage, full_current, current, pulldown;
    uint16_t off_filter;
} ChargerConfig;

_Static_assert(sizeof(ChargerConfig) == 8 && offsetof(ChargerConfig, off_filter) == 6,
               "charger settings");

typedef enum {
    CHARGE_START,
    CHARGE_CLOSE,
    CHARGE_FULL,
    CHARGE_KEEP,
    CHARGE_INPUT,
    CHARGE_OFF
} ChargeEvent;

/* The public status word is distinct from the charger interrupt codes. */
typedef enum {
    CHARGE_STATUS_NONE,
    CHARGE_STATUS_STARTED,
    CHARGE_STATUS_CLOSED,
    CHARGE_STATUS_KEEP,
    CHARGE_STATUS_FULL,
    CHARGE_STATUS_INPUT,
    CHARGE_STATUS_OFF,
    CHARGE_STATUS_UNKNOWN
} ChargeStatus;

_Static_assert(sizeof(ChargeStatus) == sizeof(uint32_t), "Charger status word");

struct DeviceNode;
extern ChargerConfig charger_config;
int charger_start(const struct DeviceNode *node, const void *config);
extern uint8_t charger_control;

void charger_update(uint8_t address, unsigned shift, unsigned width, uint8_t value);
/* Provided by control/, which posts the event to the application. */
void charger_notify(ChargeEvent code);
void charger_sample_input(void *argument);
void charger_sample_full(void *argument);
void charger_input_wake(void);
void charger_full_wake(void);

bool charger_online(void);
bool charger_input_present(void);
bool charger_active(void);

#endif
