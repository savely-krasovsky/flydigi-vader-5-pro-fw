#ifndef SI_SNIFF_WINDOW_H
#define SI_SNIFF_WINDOW_H

#include "sdk/btctrler/baseband.h"
#include "include_lib/btctrler/radio_setup.h"

typedef enum {
    SNIFF_START = 1,
    SNIFF_SUSPEND = 2,
    SNIFF_ADJUST = 3,
    SNIFF_INIT = 5,
    SNIFF_END = 6,
} SniffAction;

int classic_all_sniff(void);
unsigned radio_sniff_window(RadioLink *link, SniffAction action);

#endif
