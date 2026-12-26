#ifndef SI_SFC_BUS_H
#define SI_SFC_BUS_H

#include "driver/br23.h"
#include "driver/sfc.h"

/* The caller must run from RAM until it restores SFC_ENABLE. */
static inline void sfc_stop(void)
{
    enum { CACHE_READY = 1u << 5, SFC_BUSY = 1u << 31 };
    while (!(CACHE_CONTROL & CACHE_READY)) {
    }
    while (SFC->control & SFC_BUSY) {
    }
    SFC->control &= ~SFC_ENABLE;
}

#endif
