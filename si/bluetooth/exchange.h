#ifndef SI_CLASSIC_EXCHANGE_H
#define SI_CLASSIC_EXCHANGE_H

#include "bluetooth/baseband.h"

/* The BR23 SDK keeps Classic RF frame and slot operations together so
 * the controller can use short calls between adjacent routines. */
#define CLASSIC_RF_CODE __attribute__((section(".text.classic_rf_code")))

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
    for (RadioLink *link = (RadioLink *)baseband.links.next; (ListHead *)link != &baseband.links;  \
         link = (RadioLink *)link->entry.next)

extern ClassicExchange classic_exchange;
extern uint8_t coexistence_timer;
void radio_coexistence(void *context);

void radio_gain(RadioFrame *frame, bool automatic, int gain);
void radio_frame_power(RadioFrame *frame, unsigned level);
void radio_frame_calibrate(RadioFrame *frame);
void radio_frame_edr(RadioFrame *frame, uint8_t enable);
void radio_frame_key(RadioFrame *frame, const uint8_t *key);
void radio_frame_encryption(RadioFrame *frame, uint8_t rx, uint8_t tx);
int radio_multiple_links(void);
RadioFrame *radio_frame_alloc(void);
void radio_frame_release(RadioFrame *frame);
uint8_t radio_hop_index(RadioFrame *frame);
void radio_frame_select(RadioFrame *frame, uint8_t phase);
void radio_frame_suspend(RadioFrame *frame);
void radio_frame_phase(RadioFrame *frame, uint8_t phase);
void radio_schedule_enable(int enable);
void radio_enable_rx(RadioFrame *frame, unsigned bank);
void radio_link_enable(RadioFrame *frame, unsigned bank, uint8_t enable);
void radio_rx_pointer(RadioFrame *frame, unsigned bank, const void *buffer);
void radio_prepare_rx(RadioLink *link, unsigned bank);
void radio_fill_channels(uint8_t zero_based);

#endif
