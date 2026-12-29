#ifndef SI_CLASSIC_PORT_H
#define SI_CLASSIC_PORT_H

#include "sdk/btctrler/exchange.h"
#include "driver/br23.h"

/* BT_INTERRUPT_MASK, BT_INTERRUPT_STATUS and BT_INTERRUPT_CLEAR */
enum {
    BT_FRAME_RECEIVED = 1 << 1,
    BT_WOKEN = 1 << 2,
    BT_DISCOVERY_ALARM = 1 << 9,
    /* The interrupt only acknowledges these. Their meaning is unknown. */
    BT_INTERRUPT_BIT_0 = 1 << 0,
    BT_INTERRUPT_BIT_10 = 1 << 10,
    BT_INTERRUPT_BIT_11 = 1 << 11,
};

/* BT_COMMON_CONTROL */
enum {
    /* Set at the start, before a sleep and after it. Unknown. */
    COMMON_BIT_10 = 1 << 10,
    COMMON_SLEEP_READY = 1 << 12,
};

/* The exchange base is a live register. Each DMA field samples it independently. */
#define RADIO_DMA_OFFSET(buffer) ((uintptr_t)(buffer) - BT_EXCHANGE_BASE)

static inline uint32_t classic_latch_clock(void)
{
    BT_CLOCK_LATCH = 1;
    while (BT_CLOCK_LATCH) {
    }
    return BT_NATIVE_CLOCK;
}

#endif
