#ifndef SI_SLOT_MASK_H
#define SI_SLOT_MASK_H

#include "bluetooth/exchange.h"
#include "bluetooth/slots.h"

enum { RADIO_ACTIVE = 1, LE_RESERVED = 2, RADIO_FRAME_LIMIT = 0x800 };

static inline void radio_apply_phase(void)
{
    switch (classic_exchange.phase) {
        case 1:
            mask_even_slots();
            break;
        case 0:
            mask_odd_slots();
            break;
        default:
            unmask_slots();
            break;
    }
}

#endif
