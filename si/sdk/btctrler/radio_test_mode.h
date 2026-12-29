#ifndef SI_RADIO_TEST_MODE_H
#define SI_RADIO_TEST_MODE_H

#include "sdk/btctrler/radio_control.h"
#include "sdk/btctrler/radio_test.h"
#include "driver/br23.h"

/* TestMode.packet_type is a PacketGroup in the high four bits and the type code
 * from the packet header in the low four. */
enum PacketGroup { GROUP_ACL = 0, GROUP_ACL_EDR = 2, GROUP_VOICE_EDR = 3 };
enum { PACKET_GROUP_SHIFT = 4, PACKET_TYPE_MASK = 15 };
#define TEST_PACKET(group, type) ((group) << PACKET_GROUP_SHIFT | (type))

/* Let the hardware send its pseudorandom pattern in place of the payload. */
static inline void test_generator_start(void)
{
    BT_TEST_PATTERN |= PATTERN_ENABLE;
    BT_TEST_PATTERN &= ~PATTERN_BIT_1;
}

static inline uint8_t test_packet(RadioFrame *frame, TestMode *test, bool enhanced)
{
    test->packet_group = test->packet_type >> PACKET_GROUP_SHIFT;
    uint8_t type = test->packet_type & PACKET_TYPE_MASK;
    test->base_type = type;
    if (enhanced)
        frame->mode |= FRAME_EDR;
    else
        frame->mode &= ~FRAME_EDR;
    test->packet_length = radio_packet_limit(type, test->packet_group)->length;
    return type;
}

#endif
