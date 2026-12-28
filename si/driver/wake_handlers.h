#ifndef SI_DRIVER_WAKE_HANDLERS_H
#define SI_DRIVER_WAKE_HANDLERS_H

typedef struct {
    void (*volatile input)(void);
    void (*volatile full)(void);
} WakeHandlers;

extern WakeHandlers wake_handlers;

#endif
