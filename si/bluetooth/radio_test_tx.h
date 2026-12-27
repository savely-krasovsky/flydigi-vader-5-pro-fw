#ifndef SI_BLUETOOTH_RADIO_TEST_TX_H
#define SI_BLUETOOTH_RADIO_TEST_TX_H

#include "bluetooth/radio_test.h"
#include "reconstruction/catalog.h"
#include <string.h>

/* Both a loopback fragment and a generated pattern enter the user
 * queue. Hardware-generated patterns leave the payload untouched. */
static inline void queue_test_payload(RadioLink *link, unsigned size, const uint8_t *payload)
{
    TestMode *test = link->test;
    TransmitPacket *packet = transmit_alloc(size);
    if (!packet)
        return;
    memset(packet, 0, sizeof *packet);
    packet->packet_type = test->base_type;
    /* The DUT publishes the fragment offset and completion event
     * explicitly, even after the whole descriptor has been cleared. */
    packet->offset = 0;
    packet->length = size;
    packet->event_after = 0;
    packet->llid = ACL_START;
    if (payload)
        memcpy(packet->data, payload, size);
    else if (test->scenario != TEST_PATTERN)
        memset(packet->data, catalog.test_pattern[test->scenario], size);
    radio_test_enqueue(&packet->queue, &link->user);
}

void radio_test_fill_tx(RadioLink *link);

#endif
