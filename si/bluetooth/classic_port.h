#ifndef SI_CLASSIC_PORT_H
#define SI_CLASSIC_PORT_H

#include "bluetooth/exchange.h"
#include "driver/br23.h"

enum { BT_DISCOVERY_ALARM = 1 << 9 };

/* The exchange base is a live register. Each DMA field samples it independently. */
#define RADIO_DMA_OFFSET(buffer) ((uintptr_t)(buffer) - BT_EXCHANGE_BASE)

static inline __attribute__((always_inline)) uint32_t classic_latch_clock(void)
{
    BT_CLOCK_LATCH = 1;
    while (BT_CLOCK_LATCH) {
    }
    return BT_NATIVE_CLOCK;
}

#endif
