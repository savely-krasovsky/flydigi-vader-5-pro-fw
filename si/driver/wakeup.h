#ifndef SI_WAKEUP_H
#define SI_WAKEUP_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t pull, falling, attributes, pin;
} WakePin;

typedef struct {
    const WakePin *ports[8];
    const uint8_t *charge, *alarm, *low_voltage, *input;
} WakeConfig;

_Static_assert(sizeof(WakePin) == 4 && offsetof(WakePin, attributes) == 2, "wake pin");
_Static_assert(sizeof(WakeConfig) == 48 && offsetof(WakeConfig, charge) == 32, "wake sources");

extern const WakeConfig wake_profiles[2];
extern const WakeConfig *active_wake;
extern uint8_t wake_mask;

void wake_clear(unsigned index);
void wake_enable_pin(unsigned index);
void wake_enable(unsigned index);
void wake_disable_charger(void);
void wake_configure(const WakeConfig *config);
void wake_pin_configure(uint8_t index, const WakePin *pin);
void wake_pins_configure(const WakeConfig *config);
uint8_t wake_sources(void);

#endif
