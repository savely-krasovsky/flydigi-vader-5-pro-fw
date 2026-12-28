#ifndef SI_RADIO_TEST_H
#define SI_RADIO_TEST_H

#include "bluetooth/baseband.h"

/* Scenario is the octet in the LMP test control command. */
enum TestScenario {
    TEST_PAUSE = 0,
    TEST_TX_ZERO = 1,
    TEST_TX_ONE = 2,
    TEST_TX_ALTERNATING = 3,
    TEST_PATTERN = 4,
    TEST_ACL_LOOPBACK = 5,
    TEST_SCO_LOOPBACK = 6,
    TEST_ACL_LOOPBACK_NO_WHITENING = 7,
    TEST_SCO_LOOPBACK_NO_WHITENING = 8,
    TEST_TX_NIBBLES = 9,
    TEST_OFF = 255,
};

typedef struct TestMode {
    uint8_t scenario, hopping, tx_frequency, rx_frequency, power_mode, poll_period, packet_type;
    uint16_t data_length;
    uint8_t started;
    uint32_t base_type, bit_errors;
    int32_t frequency_offset;
    uint8_t filter_count, direction, pattern;
    int8_t tx_power;
    uint8_t packet_group;
    uint16_t packet_length;
    uint32_t correct_packets;
} TestMode;

typedef struct {
    uint16_t length, type;
} PacketLimit;

_Static_assert(sizeof(TestMode) == 36 && offsetof(TestMode, packet_type) == 6 &&
                   offsetof(TestMode, started) == 10 && offsetof(TestMode, base_type) == 12 &&
                   offsetof(TestMode, direction) == 25 && offsetof(TestMode, packet_length) == 30,
               "BR/EDR device under test");
_Static_assert(sizeof(PacketLimit) == 4, "BR/EDR packet limit");

/* The hardware numbers even MHz offsets first, then odd offsets. */
static inline uint8_t radio_frequency_index(uint8_t frequency)
{
    uint8_t index = frequency >> 1;
    if (frequency & 1)
        index += 40;
    return index;
}

uint8_t radio_test_channel(uint8_t frequency);
const PacketLimit *radio_packet_limit(unsigned type, uint8_t group);
void radio_test_enqueue(ListHead *entry, ListHead *queue);
void radio_clear_test_data(RadioLink *link);
void radio_test_receive(RadioLink *link);
void radio_test_configure(RadioLink *link);
void radio_fcc_parameters(const uint8_t *parameters);

extern const uint8_t test_pattern[10];

#endif
