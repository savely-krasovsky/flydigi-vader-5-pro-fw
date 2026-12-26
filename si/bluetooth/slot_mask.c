#include "bluetooth/slot_mask.h"
#include "bluetooth/exchange.h"

enum { SLOT_DISABLED = 1 << 12 };

void mask_even_slots(void)
{
    for (unsigned i = 0; i < RADIO_SLOTS; ++i) {
        uint16_t slot = classic_exchange.schedule[i];
        classic_exchange.schedule[i] = i & 1 ? slot & ~SLOT_DISABLED : slot | SLOT_DISABLED;
    }
}

void mask_odd_slots(void)
{
    for (unsigned i = 0; i < RADIO_SLOTS; ++i) {
        uint16_t slot = classic_exchange.schedule[i];
        classic_exchange.schedule[i] = i & 1 ? slot | SLOT_DISABLED : slot & ~SLOT_DISABLED;
    }
}

void unmask_slots(void)
{
    for (unsigned i = 0; i < RADIO_SLOTS; ++i)
        classic_exchange.schedule[i] &= ~SLOT_DISABLED;
}

void radio_schedule_bit(unsigned bit, bool set)
{
    if (set) {
        for (unsigned i = 0; i < RADIO_SLOTS; ++i)
            classic_exchange.schedule[i] |= 1u << bit;
    } else {
        for (unsigned i = 0; i < RADIO_SLOTS; ++i)
            classic_exchange.schedule[i] &= ~(1u << bit);
    }
}
