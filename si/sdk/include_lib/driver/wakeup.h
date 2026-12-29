#ifndef SI_WAKEUP_H
#define SI_WAKEUP_H

#include "driver/cpu/br23/asm/gpio.h"
#include <stddef.h>
#include <stdint.h>

/* The attribute of a source that starts the radio timer again. */
enum { WAKE_BLUETOOTH = 1u << 1 };

/* The channel of the charger input. The other channels are for the board. */
enum { WAKE_CHARGER = 7 };

/* Pads past the GPIO banks and the USB pair. */
enum { WAKE_LDO_INPUT = IO_LDOIN_DET, WAKE_AUX_INPUT = IO_LVCMP_DET };

_Static_assert(WAKE_LDO_INPUT == 63 && WAKE_AUX_INPUT == 64, "BR23 P33 wake inputs");

typedef struct {
    uint8_t pull, falling, attributes, pin;
} WakePin;

typedef struct {
    const WakePin *ports[8];
    const uint8_t *charge, *alarm, *low_voltage, *input;
} WakeConfig;

_Static_assert(sizeof(WakePin) == 4 && offsetof(WakePin, attributes) == 2, "wake pin");
_Static_assert(sizeof(WakeConfig) == 48 && offsetof(WakeConfig, charge) == 32, "wake sources");

void wake_clear(unsigned index);
void wake_enable_pin(unsigned index);
void power_wakeup_index_enable(uint8_t index);
void power_wakeup_index_disable(uint8_t index);
void wake_configure(const WakeConfig *config);
void wake_pin_configure(uint8_t index, const WakePin *pin);
void wake_pins_configure(const WakeConfig *config);

#endif
