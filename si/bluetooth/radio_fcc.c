#include "bluetooth/radio_test_mode.h"
#include "bluetooth/access_code.h"
#include "bluetooth/exchange.h"
#include "bluetooth/radio_analog.h"
#include "bluetooth/radio_pll.h"
#include <string.h>

static const uint8_t fcc_packets[] = {4, 11, 15, 0x24, 0x2a, 0x2e, 0x28, 0x2b, 0x2f};
static const uint8_t fcc_address[6] = {0x33, 0x8b, 0x9e, 0, 0, 0};
static const uint8_t fcc_parity[5] = {0xe2, 0x3a, 0x1a, 0x33, 2};

static void test_frequency(RadioFrame *frame, const TestMode *test)
{
    if (test->hopping) {
        BT_CONTROL &= ~FIXED_FREQUENCY;
    } else {
        BT_CONTROL |= FIXED_FREQUENCY;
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
    uint8_t type = test_packet(frame, test, index >= 3 && index < 9);
    uint16_t length = test->packet_length;
    TransmitPacket *packet = link->tx[0];
    packet->packet_type = type;
    packet->length = length;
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
    radio_tx_prepare(frame, 0, packet->data, packet->length, packet->llid, packet->packet_type);
    radio_tx_prepare(frame, 1, packet->data, packet->length, packet->llid, packet->packet_type);
    uint8_t format = test->direction == 0 ? 2 : 3;
    frame->format = (frame->format & 0x60) | format;
    radio_set_power(link, false, test->tx_power);
    test_frequency(frame, test);
    if (test->direction) {
        radio_test_power(false);
    } else {
        radio_test_power(true);
        radio_frame_select(frame, 0);
    }
}

void radio_fcc_parameters(const uint8_t *parameters)
{
    RadioLink *link = baseband.test_link;
    if (link)
        configure_fcc(link, parameters[0], parameters[1], parameters[2], parameters[3],
                      parameters[4], parameters[5]);
}
