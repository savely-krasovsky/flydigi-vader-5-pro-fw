/* The BR23 DUT routines share a Classic RF section. Packet lookup
 * and channel selection use local calls from test configuration. */
#pragma code_seg(".text.classic_rf_code.dut")
#include "bluetooth/radio_test_mode.h"
#include "system/interrupt.h"

/* DUT transmit patterns indexed by test scenario. Scenario 4 uses
 * the hardware generator and scenarios 5 through 8 echo RX data. */
const uint8_t test_pattern[] = {0, 0, 1, 0xaa, 0, 0, 0, 0, 0, 0x0f};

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

uint8_t radio_test_channel(uint8_t frequency)
{
    return radio_frequency_index(frequency);
}

const PacketLimit *radio_packet_limit(unsigned type, uint8_t group)
{
    unsigned count = sizeof basic_voice_limits / sizeof *basic_voice_limits;
    const PacketLimit *limits = basic_voice_limits;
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
    BT_TEST_PATTERN &= ~1u;
    switch (test->scenario) {
        case TEST_PATTERN:
            BT_TEST_PATTERN |= 1;
            BT_TEST_PATTERN &= ~2u;
            /* fall through */
        case TEST_TX_ZERO:
        case TEST_TX_ONE:
        case TEST_TX_ALTERNATING:
        case TEST_ACL_LOOPBACK_NO_WHITENING:
        case TEST_SCO_LOOPBACK_NO_WHITENING:
        case TEST_TX_NIBBLES:
            radio_set_power(link, false, 15);
            BT_CONTROL |= TEST_TRANSMIT;
            test->started = 1;
            break;
        case TEST_ACL_LOOPBACK:
        case TEST_SCO_LOOPBACK:
            radio_set_power(link, false, 15);
            BT_CONTROL &= ~TEST_TRANSMIT;
            test->started = 1;
            break;
        case TEST_PAUSE:
            test->started = 0;
            break;
        case TEST_OFF:
            BT_CONTROL &= ~TEST_TRANSMIT;
            test->started = 0;
            break;
    }
    if (test->hopping) {
        if (frame->mode >= 64)
            frame->format |= 64;
        BT_CONTROL &= ~FIXED_FREQUENCY;
    } else {
        BT_CONTROL |= FIXED_FREQUENCY;
        frame->format &= ~64u;
        frame->rx_frequency = radio_test_channel(test->rx_frequency);
        frame->tx_frequency = radio_test_channel(test->tx_frequency);
    }
    test->correct_packets = 0;
    test_packet(frame, test, test->packet_type > 31);
}

#pragma code_seg(".text.classic_rf_code.tx")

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
    radio_link_control(frame, 0, 0);
    radio_link_control(frame, 1, 0);
    interrupt_unlock();
}
