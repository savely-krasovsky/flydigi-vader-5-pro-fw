#include "sdk/btctrler/radio_test.h"
#include "sdk/btctrler/access_code.h"
#include "sdk/btctrler/classic_port.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/packet_type.h"
#include "sdk/btctrler/radio_analog.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/radio_pll.h"
#include "sdk/btctrler/radio_test_mode.h"
#include "sdk/btctrler/scan_start.h"
#include "sdk/btctrler/slots.h"
#include "kernel/interrupt.h"
#include <string.h>

void radio_test_enqueue(ListHead *entry, ListHead *queue)
{
    list_insert_tail(entry, queue);
}

/* DUT transmit patterns indexed by test scenario. Scenario 4 uses
 * the hardware generator and scenarios 5 through 8 echo RX data. */
const uint8_t test_pattern[] = {0, 0, 1, 0xaa, 0, 0, 0, 0, 0, 0x0f};

static const PacketLimit basic_limits[] = {
    {10, PACKET_DV},  {10, PACKET_HV1},  {17, PACKET_DM1},  {20, PACKET_HV2},  {27, PACKET_DH1},
    {30, PACKET_HV3}, {121, PACKET_DM3}, {183, PACKET_DH3}, {224, PACKET_DM5}, {339, PACKET_DH5},
};
static const PacketLimit enhanced_limits[] = {
    {54, PACKET_2_DH1},  {83, PACKET_3_DH1},  {367, PACKET_2_DH3},
    {552, PACKET_3_DH3}, {679, PACKET_2_DH5}, {1021, PACKET_3_DH5},
};
/* The factory has the lengths of 3-EV3 and 2-EV5 the wrong way round: 90 and 360
 * bytes are the limits of the specification. */
static const PacketLimit enhanced_voice_limits[] = {
    {60, PACKET_2_EV3},
    {360, PACKET_3_EV3},
    {90, PACKET_2_EV5},
    {540, PACKET_3_EV5},
};
static const PacketLimit basic_voice_limits[] = {
    {30, PACKET_EV3},
    {120, PACKET_EV4},
    {180, PACKET_EV5},
};

uint8_t radio_test_channel(uint8_t frequency)
{
    return radio_frequency_index(frequency);
}

const PacketLimit *radio_packet_limit(unsigned type, uint8_t group)
{
    unsigned count = sizeof basic_voice_limits / sizeof *basic_voice_limits;
    const PacketLimit *limits = basic_voice_limits;
    switch (group) {
        case GROUP_ACL:
            limits = basic_limits;
            count = sizeof basic_limits / sizeof *limits;
            break;
        case GROUP_ACL_EDR:
            limits = enhanced_limits;
            count = sizeof enhanced_limits / sizeof *limits;
            break;
        case GROUP_VOICE_EDR:
            limits = enhanced_voice_limits;
            count = sizeof enhanced_voice_limits / sizeof *limits;
            break;
        default: /* 1 is a synchronous link at the basic rate */
            break;
    }
    unsigned i;
    for (i = 0; i < count; ++i)
        if (limits[i].type == type)
            return &limits[i];
    return &limits[i - 1];
}

void radio_test_configure(RadioLink *link)
{
    TestMode *test = link->test;
    RadioFrame *frame = link->frame;
    BT_TEST_PATTERN &= ~PATTERN_ENABLE;
    switch (test->scenario) {
        case TEST_PATTERN:
            test_generator_start();
            /* fall through */
        case TEST_TX_ZERO:
        case TEST_TX_ONE:
        case TEST_TX_ALTERNATING:
        case TEST_ACL_LOOPBACK_NO_WHITENING:
        case TEST_SCO_LOOPBACK_NO_WHITENING:
        case TEST_TX_NIBBLES:
            radio_set_power(link, false, RADIO_FULL_POWER);
            BT_CONTROL |= CONTROL_TEST_TRANSMIT;
            test->started = 1;
            break;
        case TEST_ACL_LOOPBACK:
        case TEST_SCO_LOOPBACK:
            radio_set_power(link, false, RADIO_FULL_POWER);
            BT_CONTROL &= ~CONTROL_TEST_TRANSMIT;
            test->started = 1;
            break;
        case TEST_PAUSE:
            test->started = 0;
            break;
        case TEST_OFF:
            BT_CONTROL &= ~CONTROL_TEST_TRANSMIT;
            test->started = 0;
            break;
        default:
            break;
    }
    if (test->hopping) {
        if (frame->mode >= 1 << FRAME_TABLE_SHIFT)
            frame->format |= FRAME_AFH;
        BT_CONTROL &= ~CONTROL_FIXED_FREQUENCY;
    } else {
        BT_CONTROL |= CONTROL_FIXED_FREQUENCY;
        frame->format &= ~FRAME_AFH;
        frame->rx_frequency = radio_test_channel(test->rx_frequency);
        frame->tx_frequency = radio_test_channel(test->tx_frequency);
    }
    test->correct_packets = 0;
    test_packet(frame, test, test->packet_type >= TEST_PACKET(GROUP_ACL_EDR, 0));
}

void radio_clear_test_data(RadioLink *link)
{
    if (!link->test)
        return;
    RadioFrame *frame = link->frame;
    interrupt_lock();
    if (link->tx[0]) {
        transmit_release(link->tx[0]);
        if (link->tx[1] == link->tx[0])
            link->tx[1] = NULL;
        link->tx[0] = NULL;
    }
    if (link->tx[1])
        transmit_release(link->tx[1]);
    link->tx[1] = NULL;

    LIST_FOR_EACH_SAFE(entry, &link->user)
    {
        transmit_release(TRANSMIT_FROM_QUEUE(entry));
    }
    radio_link_control(frame, 0, PACKET_NULL);
    radio_link_control(frame, 1, PACKET_NULL);
    interrupt_unlock();
}

/* The packets that a certification test can ask for by index. */
enum { FIRST_EDR_PACKET = 3 };
static const uint8_t fcc_packets[] = {
    TEST_PACKET(GROUP_ACL, PACKET_DH1),       TEST_PACKET(GROUP_ACL, PACKET_DH3),
    TEST_PACKET(GROUP_ACL, PACKET_DH5),       TEST_PACKET(GROUP_ACL_EDR, PACKET_2_DH1),
    TEST_PACKET(GROUP_ACL_EDR, PACKET_2_DH3), TEST_PACKET(GROUP_ACL_EDR, PACKET_2_DH5),
    TEST_PACKET(GROUP_ACL_EDR, PACKET_3_DH1), TEST_PACKET(GROUP_ACL_EDR, PACKET_3_DH3),
    TEST_PACKET(GROUP_ACL_EDR, PACKET_3_DH5),
};

static void test_frequency(RadioFrame *frame, const TestMode *test)
{
    if (test->hopping) {
        BT_CONTROL &= ~CONTROL_FIXED_FREQUENCY;
    } else {
        BT_CONTROL |= CONTROL_FIXED_FREQUENCY;
        frame->rx_frequency = radio_frequency_index(test->rx_frequency);
        frame->tx_frequency = radio_frequency_index(test->tx_frequency);
    }
}

static void configure_fcc(RadioLink *link, uint8_t direction, uint8_t frequency, unsigned index,
                          uint8_t pattern, int8_t power, uint8_t hopping)
{
    TestMode *test = link->test;
    test->direction = direction;
    test->rx_frequency = test->tx_frequency = frequency;
    test->packet_type = fcc_packets[index];
    test->pattern = pattern;
    test->tx_power = power;
    test->hopping = hopping;
    RadioFrame *frame = link->frame;
    uint8_t type =
        test_packet(frame, test, index >= FIRST_EDR_PACKET && index < sizeof fcc_packets);
    uint16_t length = test->packet_length;
    TransmitPacket *packet = link->tx[0];
    packet->packet_type = type;
    packet->length = length;
    packet->llid = ACL_START;
    BT_INTERRUPT_MASK &= ~(BT_DISCOVERY_ALARM | BT_RX_COMPLETE | BT_TX_COMPLETE);
    radio_schedule_enable(false);
    BT_CONTROL |= CONTROL_TEST_TRANSMIT;
    if (test->pattern) {
        BT_TEST_PATTERN &= ~PATTERN_ENABLE;
        memset(packet->data, 0xff, packet->length);
        radio_pll_carrier();
        radio_fill_channels(false);
    } else {
        radio_pll_restore();
        test_generator_start();
        radio_fill_channels(true);
    }
    radio_set_offset(frame, 0);
    radio_set_address(frame, general_inquiry_address);
    radio_set_parity(frame, general_inquiry_parity);
    frame->link_control[0] &= ~FRAME_CONTROL_BIT_4;
    frame->link_control[1] &= ~FRAME_CONTROL_BIT_4;
    radio_tx_prepare(frame, 0, packet->data, packet->length, packet->llid, packet->packet_type);
    radio_tx_prepare(frame, 1, packet->data, packet->length, packet->llid, packet->packet_type);
    radio_write_format(frame, test->direction == 0 ? FRAME_MASTER : FRAME_SLAVE);
    radio_set_power(link, false, test->tx_power);
    test_frequency(frame, test);
    if (test->direction) {
        radio_test_power(false);
    } else {
        radio_test_power(true);
        radio_frame_select(frame, SLOTS_EVEN);
    }
}

void radio_fcc_parameters(const uint8_t *parameters)
{
    RadioLink *link = baseband.test_link;
    if (link)
        configure_fcc(link, parameters[0], parameters[1], parameters[2], parameters[3],
                      (int8_t)parameters[4], parameters[5]);
}
