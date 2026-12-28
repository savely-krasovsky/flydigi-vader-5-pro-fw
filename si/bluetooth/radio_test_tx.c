#pragma code_seg(".text.classic_rf_code.receive")

#include "bluetooth/radio_test_tx.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/exchange.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/radio_link.h"
#include "bluetooth/transport.h"
#include "driver/br23.h"

enum {
    TEST_COMPLETE = 250,
    APPLY_TEST = 2,
    CHANGE_ENCRYPTION = 4,
    POWER_UPDATED = 1,
    TEST_EDR = 32,
};

static void transmit_pattern(RadioLink *link)
{
    register TestMode *test __asm__("r11") = link->test;
    /* TEST_OFF clears link->test before this final poll. On the BR23
     * the status byte then comes from low RAM at offset 10. */
    if (!test->started)
        return;
    switch (test->scenario) {
        case TEST_TX_ZERO:
        case TEST_TX_ONE:
        case TEST_TX_ALTERNATING:
        case TEST_PATTERN:
        case TEST_TX_NIBBLES: {
            /* Both length fields are halfwords. Resolve the fallback before allocation. */
            register uint16_t length __asm__("r12") = test->data_length;
            if (!length)
                length = test->packet_length;
            __asm__("" : "+r"(length) : "r"(test));
            queue_test_payload(link, length, NULL);
            break;
        }
    }
}

static void test_edr(RadioFrame *frame, bool enable)
{
    if (enable) {
        frame->link_control_low |= TEST_EDR;
        frame->link_control_high |= TEST_EDR;
    } else {
        frame->link_control_low &= ~TEST_EDR;
        frame->link_control_high &= ~TEST_EDR;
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
    if (packet && packet != link->tx[!bank] && packet->offset == packet->length)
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

void radio_test_fill_tx(RadioLink *link)
{
    /* The test pattern belongs to this frame for both banks, even if
     * submitting the packet uses a new descriptor after a handoff. */
    RadioFrame *frame = link->frame;
    uint8_t banks[2] = {UINT8_MAX, UINT8_MAX};
    unsigned bank = frame->tx_toggle & 1;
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
