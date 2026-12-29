#ifndef SI_LINK_BUS_STATE_H
#define SI_LINK_BUS_STATE_H

#include "apps/gamepad/link/wire.h"
#include "apps/gamepad/link/bus.h"
#include "apps/gamepad/link/frame.h"

typedef struct {
    volatile BusPhase transfer;
    FrameResult (*report)(void);
    void (*receive)(const Frame *, unsigned);
    void (*on_select)(void);
    uint8_t select_enabled;
    uint8_t both_edges;
    void (*stage)(const void *, unsigned);
    MainSample sample;
} BusState;

extern BusState bus_state;
extern Frame main_tx;

#endif
