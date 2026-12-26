#ifndef SI_RANDOM_PAGE_H
#define SI_RANDOM_PAGE_H

#include "bluetooth/discovery.h"

enum { SEARCH_PENDING = 1, SEARCH_ACTIVE, SEARCH_PAUSED, SEARCH_DONE };
extern const ActivityOps search_ops;

struct RandomPage {
    uint8_t agc, lt_address, state, found, attempts, channel;
    uint8_t address[6], parity[5], received[18], response[18];
    uint16_t clock_offset;
    uint32_t timeout;
    RadioActivity activity;
    FhsInfo remote;
    RadioFrame *frame;
};

_Static_assert(sizeof(struct RandomPage) == 120 && offsetof(struct RandomPage, attempts) == 4 &&
                   offsetof(struct RandomPage, received) == 17 &&
                   offsetof(struct RandomPage, response) == 35 &&
                   offsetof(struct RandomPage, timeout) == 56 &&
                   offsetof(struct RandomPage, activity) == 60 &&
                   offsetof(struct RandomPage, remote.peer) == 92 &&
                   offsetof(struct RandomPage, remote.peer.parity) == 98 &&
                   offsetof(struct RandomPage, frame) == 116,
               "Vendor discovery request");

void radio_stop_random_page(void);
uint8_t radio_search_channel(uint8_t frequency);
void random_page_received(RadioFrame *frame, unsigned status);
void random_page_timeout(void);
void radio_random_page(const uint8_t *address, uint32_t timeout_ms);

#endif
