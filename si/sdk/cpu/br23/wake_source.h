#ifndef SI_WAKE_SOURCE_H
#define SI_WAKE_SOURCE_H

/* The charger sets these when it is ready to take its wake events. */
typedef struct {
    void (*volatile input)(void);
    void (*volatile full)(void);
} WakeHandlers;

extern WakeHandlers wake_handlers;

void charger_input_wake(void);
void charger_full_wake(void);

/* Acknowledge every pending source. Returns the attributes of all of them. */
unsigned collect_sources(void);

#endif
