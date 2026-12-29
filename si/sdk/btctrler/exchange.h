#ifndef SI_CLASSIC_EXCHANGE_H
#define SI_CLASSIC_EXCHANGE_H

#include "sdk/btctrler/baseband.h"
#include <stddef.h>
#include <stdint.h>

/* RADIO_SLOTS is the number of words in the schedule, which repeats after them. */
enum { RADIO_SLOTS = 16, RADIO_FRAMES = 3, RADIO_RX_BANKS = 2, RADIO_RX_SIZE = 1024 };

typedef struct {
    volatile uint16_t schedule[RADIO_SLOTS];
    uint8_t frequencies[4][80], cipher_work[16];
    RadioFrame frames[RADIO_FRAMES];
    uint8_t rx[BR_EDR_LINKS][RADIO_RX_BANKS][RADIO_RX_SIZE];
    uint8_t voice[80], update[20];
    RadioFrame *current;
    uint8_t hopping[RADIO_FRAMES];
    uint32_t last_clock[RADIO_FRAMES];
    uint8_t running, invert, allocated, phase;
} ClassicExchange;

_Static_assert(sizeof(ClassicExchange) == 5128 && offsetof(ClassicExchange, frames) == 368 &&
                   offsetof(ClassicExchange, rx) == 908 &&
                   offsetof(ClassicExchange, voice) == 5004 &&
                   offsetof(ClassicExchange, current) == 5104 &&
                   offsetof(ClassicExchange, last_clock) == 5112 &&
                   offsetof(ClassicExchange, allocated) == 5126,
               "Classic radio exchange memory");

/* FHS and role synchronization sample the low half of the DMA clock first. */
static inline uint32_t radio_rx_clock(const RadioFrame *frame)
{
    uint32_t low = frame->rx_clock_low;
    return low | ((uint32_t)frame->rx_clock_high << 16);
}

/* Each live link starts with the node in the controller's connection list. */
_Static_assert(offsetof(RadioLink, entry) == 0, "Radio link list node");
#define FOR_EACH_RADIO_LINK(link)                                                                  \
    for (RadioLink * (link) = (RadioLink *)baseband.links.next;                                    \
         (ListHead *)(link) != &baseband.links; (link) = (RadioLink *)(link)->entry.next)

/* DMA pointers have 15 bits. The controller refuses the last value. */
enum { DMA_OFFSET_LIMIT = 0x7fff };

/* An ID packet: the access code without its trailer. */
enum { ACCESS_CODE_US = 68 };

enum { HALF_SLOT_US = 312 };

/* BT_RX_WINDOW of a link before sniff mode widens it. */
enum { LINK_WINDOW_US = 46 };

/* frame->window is this much wider than BT_RX_WINDOW. */
enum { WINDOW_MARGIN_US = 20 };

/* Bit 10 of the difference between two positions is a slot borrowed. */
enum { POSITION_BORROW = 1 << 10 };

/* How late the packet started compared with the middle of the receive window. */
static inline int radio_sync_error(const RadioFrame *frame)
{
    int end = frame->rx_bit & FRAME_BIT_MASK;
    return end - ACCESS_CODE_US - (int)frame_half_window(frame);
}

extern ClassicExchange classic_exchange;
/* The LE part gets the radio between checks this far apart. */
enum { COEXISTENCE_SLOTS = 6 };
extern uint8_t coexistence_timer;
void radio_coexistence(void *context);

void radio_frame_phase(RadioFrame *frame, uint8_t phase);
void radio_enable_rx(RadioFrame *frame, unsigned bank);
void radio_link_enable(RadioFrame *frame, unsigned bank, uint8_t enable);
void radio_fill_channels(uint8_t zero_based);

void radio_sync_rx(RadioLink *link);

#endif
