#ifndef SI_SLOTS_H
#define SI_SLOTS_H

#include "sdk/btctrler/baseband.h"
#include <stdint.h>

/* The slots of a pair in which a frame may start. */
enum SlotPhase { SLOTS_EVEN = 0, SLOTS_ODD = 1, SLOTS_ALL = 2 };

unsigned radio_allocate_address(void);

uint32_t classic_clock(void);

void radio_frame_release(RadioFrame *frame);
uint8_t radio_hop_index(RadioFrame *frame);
void radio_frame_select(RadioFrame *frame, uint8_t phase);
void radio_frame_suspend(RadioFrame *frame);
void radio_schedule_enable(int enable);
void radio_rx_pointer(RadioFrame *frame, unsigned bank, const void *buffer);

extern uint8_t schedule_flags;

void mask_even_slots(void);
void mask_odd_slots(void);
void unmask_slots(void);
void radio_schedule_bit(int bit, int set);

uint8_t slot_timer_allocate(void);
void slot_timer_release(uint8_t index);
void slot_timer_schedule(uint8_t index, SlotCallback callback, void *context, uint32_t delay,
                         uint32_t start);
void slot_timer_set(uint8_t index, SlotCallback callback, void *context, uint32_t delay);
void slot_timer_reset(uint8_t index, uint32_t delay);

#endif
