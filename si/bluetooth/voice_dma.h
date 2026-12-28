#ifndef SI_VOICE_DMA_H
#define SI_VOICE_DMA_H

#include "driver/br23.h"
#include <stdbool.h>

enum { VOICE_ENABLE = 1u << 16, VOICE_ACTIVE = 1u << 5 };

/* Sample the live exchange base for the high bank before the low bank. */
#define WRITE_VOICE_DMA(port, first, second)                                                       \
    do {                                                                                           \
        uint32_t high = (uintptr_t)(second) - BT_EXCHANGE_BASE;                                    \
        uint32_t low = (uintptr_t)(first) - BT_EXCHANGE_BASE;                                      \
        (port) = high << 16 | low;                                                                 \
    } while (0)

#endif
