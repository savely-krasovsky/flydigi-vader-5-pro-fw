#ifndef SI_PORT_WKUP_H
#define SI_PORT_WKUP_H

#include <stdint.h>

/* This GPIO interrupt runs while the CPU is awake. The PMU has separate wake inputs. */
enum { PORT_WKUP_RISING, PORT_WKUP_FALLING, PORT_WKUP_BOTH };

/* Dual-edge mode starts with a falling edge on a pulled-up input.
 * Pass NULL to keep the callback when changing the trigger. */
void port_wkup_interrupt_init(unsigned pin, uint8_t trigger_edge, void (*callback)(void));

#endif
