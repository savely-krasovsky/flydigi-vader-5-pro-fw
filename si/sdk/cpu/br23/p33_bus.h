#ifndef SI_P33_BUS_H
#define SI_P33_BUS_H

#include "driver/p33.h"
#include "kernel/interrupt.h"
#include <stdint.h>

/* Start a burst write. p33_cs_h selects the RTC or PMU bank and locks IRQs
 * until p33_cs_l. The first two bytes carry the ten-bit register address. */
static inline void p33_write_begin(uint16_t address)
{
    p33_cs_h(address);
    p33_buf((address >> 8) & 3);
    p33_buf(address);
}

/* PMU timer words are shifted most significant byte first.
 * The entire word belongs to the selected register transaction. */
#define P33_WRITE_WORD(word)                                                                       \
    do {                                                                                           \
        uint32_t value = (word);                                                                   \
        p33_buf(value >> 24);                                                                      \
        p33_buf(value >> 16);                                                                      \
        p33_buf(value >> 8);                                                                       \
        p33_buf(value);                                                                            \
    } while (0)

#endif
