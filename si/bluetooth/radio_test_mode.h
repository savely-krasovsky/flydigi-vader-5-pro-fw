#ifndef SI_RADIO_TEST_MODE_H
#define SI_RADIO_TEST_MODE_H

#include "bluetooth/radio_test.h"
#include "driver/br23.h"

enum { FIXED_FREQUENCY = 1 << 16, TEST_TRANSMIT = 1 << 19, EDR = 1 << 3 };

static inline uint8_t test_packet(RadioFrame *frame, TestMode *test, bool enhanced)
{
    test->packet_group = test->packet_type >> 4;
    uint8_t type = test->packet_type & 15;
    test->base_type = type;
    if (enhanced)
        frame->mode |= EDR;
    else
        frame->mode &= ~EDR;
    test->packet_length = radio_packet_limit(type, test->packet_group)->length;
    return type;
}

#endif
