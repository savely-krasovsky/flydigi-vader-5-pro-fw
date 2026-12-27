#pragma code_seg(".text.classic_rf_code.receive")

#include "bluetooth/radio_test.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/exchange.h"
#include "bluetooth/rx_banks.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/radio_link.h"
#include "bluetooth/transport.h"
#include "driver/br23.h"
#include "reconstruction/catalog.h"
#include <string.h>

enum {
    RX_GOOD = 0x8f,
    RX_SYNC = 2,
    TEST_COMPLETE = 250,
    APPLY_TEST = 2,
    CHANGE_ENCRYPTION = 4,
    POWER_UPDATED = 1,
    TEST_EDR = 32,
};

static inline void queue_payload(RadioLink *link, unsigned size, const uint8_t *payload)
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

static void transmit_pattern(RadioLink *link)
{
    TestMode *test = link->test;
    /* TEST_OFF clears link->test before this final poll. On the BR23
     * the status byte then comes from low RAM at offset 10. */
    if (!test->started)
        return;
    switch (test->scenario) {
        case TEST_TX_ZERO:
        case TEST_TX_ONE:
        case TEST_TX_ALTERNATING:
        case TEST_PATTERN:
        case TEST_TX_NIBBLES:
            queue_payload(link, test->data_length ? test->data_length : test->packet_length, NULL);
            break;
    }
}

static void test_edr(RadioFrame *frame, bool enable)
{
    for (unsigned bank = 0; bank < 2; bank++) {
        if (enable)
            frame->link_control[bank] |= TEST_EDR;
        else
            frame->link_control[bank] &= ~TEST_EDR;
    }
}

static void finish_packet(RadioLink *link, RadioFrame *frame, TransmitPacket *packet)
{
    if (packet->actions & APPLY_TEST) {
        radio_test_configure(link);
        if (link->test->scenario == TEST_OFF) {
            lmp_emit_event(TEST_COMPLETE, catalog.opcode_only, 0);
            lmp_free(link->test);
            link->test = NULL;
        }
    }
    if (packet->llid == ACL_CONTROL) {
        if (packet->data[0] >= LMP_ESCAPE_EXTENDED && packet->data[1] == 1 && packet->data[3] == 11)
            radio_frame_edr(link->frame, true);
        if (link->test) {
            if (link->test->scenario == TEST_PATTERN)
                BT_TEST_PATTERN |= 1;
            if (link->test->started && !link->test_connection)
                test_edr(frame, true);
        }
    }
    unsigned mode = packet->encryption_after;
    if (mode & CHANGE_ENCRYPTION)
        radio_frame_encryption(link->frame, (mode >> 1) & 1, mode & 1);
    if (packet->event_after)
        controller_post_link(link, 1, packet->event_after);
    if (packet->actions & POWER_UPDATED)
        link->power_control.flags &= ~LINK_POWER_PENDING;
    transmit_release(packet);
}

static void transmit_test(RadioLink *link, unsigned bank, TransmitPacket *packet)
{
    RadioFrame *frame = link->frame;
    unsigned mode = packet->encryption_before;
    if (mode & CHANGE_ENCRYPTION)
        radio_frame_encryption(frame, (mode >> 1) & 1, mode & 1);
    if (packet->event_before)
        controller_post_link(link, 1, packet->event_before);
    radio_tx_prepare(frame, bank, packet->data, packet->length, packet->llid, packet->packet_type);
    packet->offset = packet->length;
    list_unlink(&packet->queue);
    radio_tx_clear(frame, bank);
}

static void submit_test(RadioLink *link, RadioFrame *frame, unsigned bank)
{
    TransmitPacket *packet = link->tx[bank];
    if (packet && packet != link->tx[bank ^ 1] && packet->offset == packet->length)
        finish_packet(link, frame, packet);
    transmit_pattern(link);
    packet = transmit_front(&link->control);
    if (packet) {
        BT_TEST_PATTERN &= ~1u;
        if (!link->test_connection)
            test_edr(frame, false);
        /* A control packet marks the other bank empty before submission.
         * The selected bank is cleared on the current frame in transmit_test. */
        if (bank)
            frame->tx_control[0] |= 1;
        else
            frame->tx_control[1] |= 1;
    } else {
        packet = transmit_front(&link->user);
    }
    if (packet)
        transmit_test(link, bank, packet);
    link->tx[bank] = packet;
}

static void fill_banks(RadioLink *link)
{
    /* The test pattern belongs to this frame for both banks, even if
     * submitting the packet uses a new descriptor after a handoff. */
    RadioFrame *frame = link->frame;
    unsigned bank = frame->tx_toggle & 1;
    uint8_t banks[2] = {UINT8_MAX, UINT8_MAX};
    for (unsigned i = 0; i < 2; ++i) {
        if (bank) {
            if ((frame->tx_control[1] & 1) || !(frame->link_control_high & 14))
                banks[i] = bank;
            bank = 0;
        } else {
            if ((frame->tx_control[0] & 1) || !(frame->link_control_low & 14))
                banks[i] = bank;
            bank = 1;
        }
    }
    for (unsigned i = 0; i < 2; ++i) {
        if (banks[i] != UINT8_MAX)
            submit_test(link, frame, banks[i]);
    }
}

static inline ReceivePacket *copy_rx(RadioLink *link, unsigned bank, unsigned length, unsigned llid)
{
    ReceivePacket *packet = receive_alloc(0, length);
    if (packet) {
        packet->length = length;
        packet->llid = llid;
        memcpy(packet->data, link->rx_buffer[bank], length);
    }
    return packet;
}

static bool receive_data(RadioLink *link, unsigned bank, uint16_t status, uint16_t header)
{
    uint16_t type = status & 15;
    uint16_t length = (header >> 3) & 1023;
    uint8_t llid = header & 3;
    if (type < 3)
        return false;
    if (!length)
        return false;
    if (llid == ACL_CONTROL) {
        if (type != 3 || (status >> 8) != RX_GOOD)
            return false;
        ReceivePacket *packet = copy_rx(link, bank, length, llid);
        radio_enable_rx(link->frame, bank);
        if (link->received.next == &link->received)
            controller_post_link(link, 1, LINK_PACKET_RECEIVED);
        receive_enqueue(&link->received, packet);
        return true;
    }
    ReceivePacket *packet = copy_rx(link, bank, length, llid);
    TestMode *test = link->test;
    if (test->started && test->scenario != TEST_PAUSE && test->scenario != TEST_OFF) {
        switch (test->scenario) {
            case TEST_ACL_LOOPBACK:
            case TEST_SCO_LOOPBACK:
            case TEST_ACL_LOOPBACK_NO_WHITENING:
            case TEST_SCO_LOOPBACK_NO_WHITENING:
                if (length > test->packet_length)
                    length = test->packet_length;
                queue_payload(link, length, packet->data);
                break;
        }
    }
    receive_release(packet);
    return false;
}

void radio_test_receive(RadioLink *link)
{
    RadioFrame *frame = link->frame;
    RadioRxSnapshot ready = radio_rx_snapshot(frame);
    unsigned first = frame->rx_toggle & 1;
    /* Queuing a control packet hands RX rearming to its handler
     * for the remainder of this interrupt. Both banks still drain. */
    uint8_t rearm = true;
    for (;;) {
        unsigned bank = radio_rx_select(ready, first, UINT8_MAX);
        if (bank == UINT8_MAX)
            return;
        radio_link_enable(frame, bank, false);
        /* Sample the complete descriptor before synchronizing. The
         * baseband can advance this bank while the window is read. */
        uint16_t status = frame->rx_status[bank];
        uint16_t header = frame->rx_header[bank];
        uint8_t flags = status >> 8;
        if ((link->mode_flags & 1) && (flags & RX_SYNC) && (link->link_flags & LINK_SLAVE))
            radio_sync_rx(link);
        if (flags == RX_GOOD || ((flags & RX_SYNC) && link->test->started)) {
            if (receive_data(link, bank, status, header))
                rearm = false;
            radio_refresh_supervision(link);
        } else if ((flags & 0x12) == RX_SYNC) {
            radio_refresh_supervision(link);
        }
        if (rearm)
            radio_enable_rx(frame, bank);
        fill_banks(link);
        if (!radio_rx_advance(&ready, bank))
            break;
    }
}
