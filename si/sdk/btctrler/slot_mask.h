#ifndef SI_SLOT_MASK_H
#define SI_SLOT_MASK_H

#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/slots.h"

/* schedule_flags, and the bound of a frame offset in a schedule word. */
enum { RADIO_ACTIVE = 1, LE_RESERVED = 2, RADIO_FRAME_LIMIT = 0x800 };

/* Bits of a schedule word above the offset of the frame. */
enum { SLOT_DISABLED_BIT = 12, SLOT_DISABLED = 1 << SLOT_DISABLED_BIT };

static inline void radio_apply_phase(void)
{
    switch (classic_exchange.phase) {
        case SLOTS_ODD:
            mask_even_slots();
            break;
        case SLOTS_EVEN:
            mask_odd_slots();
            break;
        default:
            unmask_slots();
            break;
    }
}

#endif
