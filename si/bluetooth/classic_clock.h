#ifndef SI_CLASSIC_CLOCK_H
#define SI_CLASSIC_CLOCK_H

#include "bluetooth/baseband.h"
#include "kernel/interrupt.h"

enum { CLASSIC_CLOCK_WRAP = 1 << 27 };

/* Sample the live frame offset high word first. */
static inline uint32_t frame_clock_offset(const RadioFrame *frame)
{
    uint32_t offset = (uint32_t)frame->clock_offset_high << 16;
    return offset | frame->clock_offset_low;
}

uint32_t classic_clock(void);
uint32_t radio_clock_offset(const RadioLink *link);
int32_t radio_bit_offset(const RadioLink *link);
unsigned radio_slot_offset(const RadioLink *link);
uint32_t radio_native_clock(void);
void radio_link_clocks(RadioLink *link, uint32_t *adjusted, uint32_t *native);
uint32_t radio_link_clock(RadioLink *link);
uint32_t classic_bit_clock(void);
uint32_t classic_clock_add(uint32_t clock, uint32_t slots);
bool classic_clock_ahead(uint32_t target, uint32_t now);
int32_t classic_clock_elapsed(uint32_t start, uint32_t now);

void classic_cancel_supervision(void);
void classic_cancel_sleep(void);
INTERRUPT void classic_clock_irq(void);

#endif
