#include "sdk/btctrler/radio_test_tx.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btstack/commands.h"
#include "sdk/btctrler/controller_mail.h"
#include "sdk/btctrler/lmp_release.h"
#include "sdk/btctrler/radio_control.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/radio_tx.h"
#include "sdk/btctrler/rx_banks.h"
#include "sdk/btctrler/transport.h"
#include "driver/br23.h"

/* Only NULL and POLL have none of these bits in the packet type. */
enum { DATA_PACKET = 14 };

static void transmit_pattern(RadioLink *link)
{
    TestMode *test = link->test;
    /* TEST_OFF clears link->test before this final poll. On the BR23
     * the status byte then comes from low RAM at offset 10. */
    if (!test->started) /* NOLINT(clang-analyzer-core.NullDereference): the factory does this */
        return;
    switch (test->scenario) {
        case TEST_TX_ZERO:
        case TEST_TX_ONE:
        case TEST_TX_ALTERNATING:
        case TEST_PATTERN:
        case TEST_TX_NIBBLES: {
            uint16_t length = test->data_length;
            if (!length)
                length = test->packet_length;
            queue_test_payload(link, length, NULL);
            break;
        }
        default:
            break;
    }
}

static void mark_test_data(RadioFrame *frame, bool enable)
{
    if (enable) {
        frame->link_control_low |= FRAME_TEST_DATA;
        frame->link_control_high |= FRAME_TEST_DATA;
    } else {
        frame->link_control_low &= ~FRAME_TEST_DATA;
        frame->link_control_high &= ~FRAME_TEST_DATA;
    }
}

static void finish_packet(RadioLink *link, RadioFrame *frame, TransmitPacket *packet)
{
    if (packet->actions & LMP_TEST) {
        radio_test_configure(link);
        if (link->test->scenario == TEST_OFF) {
            lmp_emit_event(HCI_EVENT_TEST_COMPLETE, opcode_only, 0);
            lmp_free(link->test);
            link->test = NULL;
        }
    }
    if (packet->llid == ACL_CONTROL) {
        if (radio_accepts_edr(packet))
            radio_frame_edr(link->frame, true);
        if (link->test) {
            if (link->test->scenario == TEST_PATTERN)
                BT_TEST_PATTERN |= PATTERN_ENABLE;
            if (link->test->started && !link->test_connection)
                mark_test_data(frame, true);
        }
    }
    radio_change_encryption(link->frame, packet->encryption_after);
    if (packet->event_after)
        controller_post_link(link, 1, packet->event_after);
    if (packet->actions & LMP_POWER)
        link->power_control.flags &= ~LINK_POWER_PENDING;
    transmit_release(packet);
}

static void transmit_test(RadioLink *link, unsigned bank, TransmitPacket *packet)
{
    RadioFrame *frame = link->frame;
    radio_change_encryption(frame, packet->encryption_before);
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
    if (packet && packet != link->tx[!bank] && packet->offset == packet->length)
        finish_packet(link, frame, packet);
    transmit_pattern(link);
    packet = transmit_front(&link->control);
    if (packet) {
        BT_TEST_PATTERN &= ~PATTERN_ENABLE;
        if (!link->test_connection)
            mark_test_data(frame, false);
        /* A control packet marks the other bank empty before submission.
         * The selected bank is cleared on the current frame in transmit_test. */
        if (bank)
            frame->tx_control[0] |= FRAME_BANK_DONE;
        else
            frame->tx_control[1] |= FRAME_BANK_DONE;
    } else {
        packet = transmit_front(&link->user);
    }
    if (packet)
        transmit_test(link, bank, packet);
    link->tx[bank] = packet;
}

void radio_test_fill_tx(RadioLink *link)
{
    /* The test pattern belongs to this frame for both banks, even if
     * submitting the packet uses a new descriptor after a handoff. */
    RadioFrame *frame = link->frame;
    uint8_t banks[2] = {NO_BANK, NO_BANK};
    unsigned bank = frame->tx_toggle & 1;
    for (unsigned i = 0; i < 2; ++i) {
        if (bank) {
            if ((frame->tx_control[1] & FRAME_BANK_DONE) ||
                !(frame->link_control_high & DATA_PACKET))
                banks[i] = bank;
            bank = 0;
        } else {
            if ((frame->tx_control[0] & FRAME_BANK_DONE) ||
                !(frame->link_control_low & DATA_PACKET))
                banks[i] = bank;
            bank = 1;
        }
    }
    for (unsigned i = 0; i < 2; ++i) {
        if (banks[i] != NO_BANK)
            submit_test(link, frame, banks[i]);
    }
}
