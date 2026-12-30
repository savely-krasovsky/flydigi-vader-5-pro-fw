#ifndef SI_WAKE_SOURCE_H
#define SI_WAKE_SOURCE_H

#include <stdint.h>

void charge_set_callback(void (*full)(void), void (*input)(void));
void sub_wakeup_isr(void);
void charge_wakeup_isr(void);

/* Acknowledge every pending source. Returns the attributes of all of them. */
uint8_t power_wakeup_exit(void);

#endif
