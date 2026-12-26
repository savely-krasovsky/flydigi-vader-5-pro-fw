#ifndef SI_VOICE_DMA_H
#define SI_VOICE_DMA_H

#include "driver/br23.h"

static inline uint32_t voice_dma_pair(const uint8_t *first, const uint8_t *second)
{
    uint32_t high = (uintptr_t)second - BT_EXCHANGE_BASE;
    uint32_t low = (uintptr_t)first - BT_EXCHANGE_BASE;
    return high << 16 | low;
}

#endif
