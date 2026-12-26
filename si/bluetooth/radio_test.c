#include "bluetooth/radio_test.h"
#include "bluetooth/access_code.h"
#include "bluetooth/exchange.h"
#include "bluetooth/radio_analog.h"
#include "bluetooth/radio_pll.h"
#include "driver/br23.h"
#include <string.h>

enum { FIXED_FREQUENCY = 1 << 16, TEST_TRANSMIT = 1 << 19, EDR = 1 << 3 };

static const PacketLimit basic_limits[] = {
    {10, 8}, {10, 5},   {17, 3},   {20, 6},   {27, 4},
    {30, 7}, {121, 10}, {183, 11}, {224, 14}, {339, 15},
};
static const PacketLimit enhanced_limits[] = {
    {54, 4}, {83, 8}, {367, 10}, {552, 11}, {679, 14}, {1021, 15},
};
static const PacketLimit enhanced_voice_limits[] = {
    {60, 6},
    {360, 7},
    {90, 12},
    {540, 13},
};
static const PacketLimit basic_voice_limits[] = {{30, 7}, {120, 12}, {180, 13}};

unsigned radio_test_channel(unsigned frequency)
{
    return radio_frequency_index(frequency);
}

const PacketLimit *radio_packet_limit(unsigned type, unsigned group)
{
    const PacketLimit *limits;
    unsigned count;
    switch (group) {
        case 0:
            limits = basic_limits;
            count = sizeof basic_limits / sizeof *limits;
            break;
        case 2:
            limits = enhanced_limits;
            count = sizeof enhanced_limits / sizeof *limits;
            break;
        case 3:
            limits = enhanced_voice_limits;
            count = sizeof enhanced_voice_limits / sizeof *limits;
            break;
        default:
            limits = basic_voice_limits;
            count = sizeof basic_voice_limits / sizeof *limits;
            break;
    }
    for (unsigned i = 0; i < count; ++i)
        if (limits[i].type == type)
            return limits + i;
    return limits + count - 1;
}

static void configure_frequency(RadioFrame *frame, const TestMode *test)
{
    if (test->hopping) {
        BT_CONTROL &= ~FIXED_FREQUENCY;
    } else {
        BT_CONTROL |= FIXED_FREQUENCY;
        frame->rx_frequency = radio_test_channel(test->rx_frequency);
        frame->tx_frequency = radio_test_channel(test->tx_frequency);
    }
}

static void configure_type(RadioFrame *frame, TestMode *test, bool enhanced)
{
    test->packet_group = test->packet_type >> 4;
    test->base_type = test->packet_type & 15;
    if (enhanced)
        frame->mode |= EDR;
    else
        frame->mode &= ~EDR;
    test->packet_length = radio_packet_limit(test->base_type, test->packet_group)->length;
}

void radio_test_configure(RadioLink *link)
{
    TestMode *test = link->test;
    RadioFrame *frame = link->frame;
    BT_TEST_PATTERN &= ~1u;
    switch (test->scenario) {
        case 4:
            BT_TEST_PATTERN |= 1;
            BT_TEST_PATTERN &= ~2u;
            /* fall through */
        case 1:
        case 2:
        case 3:
        case 7:
        case 8:
        case 9:
            radio_set_power(link, false, 15);
            BT_CONTROL |= TEST_TRANSMIT;
            test->started = 1;
            break;
        case 5:
        case 6:
            radio_set_power(link, false, 15);
            BT_CONTROL &= ~TEST_TRANSMIT;
            test->started = 1;
            break;
        case 0:
            test->started = 0;
            break;
        case 255:
            BT_CONTROL &= ~TEST_TRANSMIT;
            test->started = 0;
            break;
    }
    if (test->hopping) {
        if (frame->mode >= 64)
            frame->format |= 64;
    } else {
        frame->format &= ~64u;
    }
    configure_frequency(frame, test);
    test->correct_packets = 0;
    configure_type(frame, test, test->packet_type > 31);
}

static const uint8_t fcc_packets[] = {4, 11, 15, 0x24, 0x2a, 0x2e, 0x28, 0x2b, 0x2f};
static const uint8_t fcc_address[6] = {0x33, 0x8b, 0x9e, 0, 0, 0};
static const uint8_t fcc_parity[5] = {0xe2, 0x3a, 0x1a, 0x33, 2};

void radio_fcc_parameters(const uint8_t *parameters)
{
    RadioLink *link = baseband.test_link;
    if (!link)
        return;

    TestMode *test = link->test;
    test->direction = parameters[0];
    test->tx_frequency = test->rx_frequency = parameters[1];
    test->packet_type = fcc_packets[parameters[2]];
    test->pattern = parameters[3];
    test->tx_power = parameters[4];
    test->hopping = parameters[5];
    RadioFrame *frame = link->frame;
    configure_type(frame, test, parameters[2] >= 3 && parameters[2] < 9);
    TransmitPacket *packet = link->tx[0];
    packet->packet_type = test->base_type;
    packet->length = test->packet_length;
    packet->llid = ACL_START;
    BT_INTERRUPT_MASK &= ~0x203u;
    radio_schedule_enable(false);
    BT_CONTROL |= TEST_TRANSMIT;
    if (test->pattern) {
        BT_TEST_PATTERN &= ~1u;
        memset(packet->data, 0xff, packet->length);
        radio_pll_carrier();
        radio_fill_channels(false);
    } else {
        radio_pll_restore();
        BT_TEST_PATTERN |= 1;
        BT_TEST_PATTERN &= ~2u;
        radio_fill_channels(true);
    }
    radio_set_offset(frame, 0);
    radio_set_address(frame, fcc_address);
    radio_set_parity(frame, fcc_parity);
    frame->link_control[0] &= ~0x10u;
    frame->link_control[1] &= ~0x10u;
    for (unsigned bank = 0; bank < 2; ++bank)
        radio_tx_prepare(frame, bank, packet->data, packet->length, packet->llid,
                         packet->packet_type);
    frame->format = (frame->format & 0x60) | (test->direction ? 3 : 2);
    radio_set_power(link, false, test->tx_power);
    configure_frequency(frame, test);
    radio_test_power(!test->direction);
    if (!test->direction)
        radio_frame_select(frame, 0);
}

void radio_test_enqueue(ListHead *entry, ListHead *queue)
{
    list_insert_tail(entry, queue);
}
