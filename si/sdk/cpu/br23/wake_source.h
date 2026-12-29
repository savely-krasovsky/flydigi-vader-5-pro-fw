#ifndef SI_WAKE_SOURCE_H
#define SI_WAKE_SOURCE_H

void charge_set_callback(void (*full)(void), void (*input)(void));
void sub_wakeup_isr(void);
void charge_wakeup_isr(void);

/* Acknowledge every pending source. Returns the attributes of all of them. */
unsigned collect_sources(void);

#endif
