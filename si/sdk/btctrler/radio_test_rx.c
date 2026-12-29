#include "sdk/btctrler/radio_test_rx.h"
#include "sdk/btctrler/controller_mail.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/packet_type.h"
#include "sdk/btctrler/radio_link.h"
#include "sdk/btctrler/radio_test_tx.h"
#include "sdk/btctrler/rx_banks.h"
#include <string.h>

typedef struct {
    uint16_t type, length;
    uint8_t llid, flags;
} RadioRxHeader;

/* Sample both DMA halfwords before synchronization can replace
 * the selected packet. The ten-bit payload length spans two bytes. */
static inline RadioRxHeader test_rx_header(const RadioFrame *frame, unsigned bank)
{
    uint16_t status = frame->rx_status[bank];
    uint16_t header = frame->rx_header[bank];
    return (RadioRxHeader){
        .type = frame_packet_type(status),
        .llid = frame_payload_llid(header),
        .length = frame_payload_length(header),
        .flags = frame_flags(status),
    };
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

static bool receive_data(RadioLink *link, unsigned bank, RadioRxHeader packet_header, bool valid)
{
    uint16_t type = packet_header.type;
    uint8_t llid = packet_header.llid;
    unsigned length = packet_header.length;
    if (!length)
        return false;
    if (llid == ACL_CONTROL) {
        if (type != PACKET_DM1 || !valid)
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
            case TEST_SCO_LOOPBACK_NO_WHITENING: {
                unsigned limit = test->packet_length;
                unsigned count = limit < length ? limit : length;
                queue_test_payload(link, count, packet->data);
                break;
            }
            default:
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
        unsigned bank = radio_rx_select(ready, first, NO_BANK);
        if (bank == NO_BANK)
            return;
        radio_link_enable(frame, bank, false);
        RadioRxHeader header = test_rx_header(frame, bank);
        uint8_t flags = header.flags;
        if ((link->mode_flags & MODE_AWAKE) && (link->link_flags & LINK_SLAVE) &&
            (flags & FRAME_RX_SYNC))
            radio_sync_rx(link);
        bool valid = flags == FRAME_RX_GOOD;
        if (valid || ((flags & FRAME_RX_SYNC) && link->test->started)) {
            if (header.type >= PACKET_DM1 && receive_data(link, bank, header, valid))
                rearm = false;
            radio_refresh_supervision(link);
        } else if ((flags & (FRAME_RX_SYNC | FRAME_RX_BIT_4)) == FRAME_RX_SYNC) {
            radio_refresh_supervision(link);
        }
        if (rearm)
            radio_enable_rx(frame, bank);
        radio_test_fill_tx(link);
        if (!radio_rx_advance(&ready, bank))
            break;
    }
}
