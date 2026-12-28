#ifndef SI_SNIFF_WINDOW_H
#define SI_SNIFF_WINDOW_H

#include "bluetooth/baseband.h"

typedef struct SniffWindow {
    struct {
        uint16_t step, initial;
    } normal, low_power;
    uint8_t policy;
} SniffWindow;

extern SniffWindow sniff_window;

typedef enum {
    SNIFF_START = 1,
    SNIFF_SUSPEND = 2,
    SNIFF_ADJUST = 3,
    SNIFF_INIT = 5,
    SNIFF_END = 6,
} SniffAction;

_Static_assert(sizeof(SniffWindow) == 10 && offsetof(SniffWindow, low_power) == 4 &&
                   offsetof(SniffWindow, policy) == 8,
               "Sniff clock policy");

void radio_sniff_configure(const SniffWindow *window);
void radio_sniff_init(void);
unsigned radio_sniff_window(RadioLink *link, SniffAction action);

#endif
