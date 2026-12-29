#ifndef SI_LINK_BUS_STATE_H
#define SI_LINK_BUS_STATE_H

#include "link/wire.h"
#include "link/bus.h"
#include "link/frame.h"

typedef struct {
    volatile BusPhase transfer;
    FrameResult (*report)(void);
    void (*receive)(const Frame *, unsigned);
    void (*stage)(const void *, unsigned);
    MainSample sample;
} BusState;

extern BusState bus_state;
extern Frame main_tx;

#endif
