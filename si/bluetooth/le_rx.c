#include "bluetooth/le_rx.h"
#include "bluetooth/le_adv_radio.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_tx.h"
#include "bluetooth/le_link.h"
#include "bluetooth/le_queue.h"
#include "bluetooth/le_timing.h"
#include "driver/br23.h"
#include "driver/ccm.h"
#include "system/fault.h"
#include <string.h>

#pragma code_seg(".text.le.rx")

struct LeReceive *le_rx_alloc(unsigned size)
{
    struct LeReceive *packet = le_dma_alloc(false, size + sizeof *packet);
    if (packet && ((uintptr_t)packet & 3)) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    return packet;
}

uint8_t le_rx_refill(LeRadio *radio, int bank)
{
    enum { BUFFER_FREE = 1 };
    volatile uint8_t *control = bank ? &radio->frame.rx1_control : &radio->frame.rx0_control;
    if (!(*control & BUFFER_FREE))
        return false;

    struct LeReceive *packet = le_rx_alloc(LE_RX_CAPACITY);
    radio->rx[bank] = packet;
    if (packet) {
        volatile uint16_t *pointer = bank ? &radio->frame.rx1_pointer : &radio->frame.rx0_pointer;
        *pointer = le_offset(packet->payload);
        *control &= ~BUFFER_FREE;
    }
    return true;
}

#pragma code_seg()

static bool address_matches(const LeAddress *address, unsigned kind, const uint8_t *data)
{
    return address->kind == kind && !memcmp(address->address, data, sizeof address->address);
}

static bool receive_allowed(LeRadio *radio, const struct LeReceive *packet)
{
    unsigned type = packet->header & LE_TYPE;
    unsigned sender = (packet->header >> 7) & 1;
    switch (radio->state) {
        case LE_SCANNING:
            return type != SCAN_REQ && type != CONNECT_IND;
        case LE_ADVERTISING:
            if (type <= ADV_SCAN_IND && type != SCAN_REQ && type != CONNECT_IND)
                return false;
            if (type == CONNECT_IND && !radio->privacy &&
                (radio->tx[0]->header & LE_TYPE) == ADV_DIRECT_IND)
                return address_matches(&radio->peer, sender, packet->payload);
            break;
        case LE_INITIATING:
            switch (type) {
                case ADV_IND:
                case ADV_NONCONN_IND:
                case SCAN_RSP:
                case ADV_SCAN_IND:
                    return address_matches(&radio->peer, sender, packet->payload);
                case SCAN_REQ:
                case CONNECT_IND:
                    return false;
                case ADV_DIRECT_IND:
                    if (!radio->privacy)
                        return address_matches(&radio->local, (packet->header >> 6) & 1,
                                               packet->payload + 6);
                    break;
            }
            break;
    }
    return true;
}

static void received_request(LeRadio *radio, const struct LeReceive *packet)
{
    switch (packet->header & LE_TYPE) {
        case SCAN_REQ:
            le_peer_address(radio, (packet->header >> 7) & 1, packet->payload);
            break;
        case CONNECT_IND: {
            /* The next two TX descriptors carry empty data PDUs with
             * alternating sequence numbers. Both advertising buffers
             * are returned before switching to connection callbacks. */
            LeFrame *frame = &radio->frame;
            unsigned sequence = (frame->tx_toggle & 1) << 2;
            frame->tx0_adv = (packet->header >> 2) & 16;
            frame->tx0_data = sequence | 1;
            frame->tx1_adv = (packet->header >> 2) & 16;
            frame->tx1_data = sequence ^ 5;
            radio->tx_sequence = 0;
            le_dma_release(radio->tx[0]);
            le_dma_release(radio->tx[1]);
            radio->tx[0] = radio->tx[1] = NULL;
            break;
        }
        default:
            cpu_assert_debug();
            for (;;) {
            }
    }
}

void le_rx_frame(LeSlot *slot, struct LeReceive *packet, uint8_t bank)
{
    enum { GOOD = 1, EMPTY = 12, LLID = 3 << LE_LLID_SHIFT, CONTINUATION = 1 << LE_LLID_SHIFT };
    LeRadio *radio = slot->radio;
    LeFrame *frame = &radio->frame;
    unsigned status = frame->rx_status[bank];
    unsigned adv = frame->rx_adv[bank];
    unsigned data = frame->rx_data[bank];
    packet->length = data >> 8;
    packet->header = (packet->header & 0xf800) | (adv & LE_TYPE) | ((adv & 0x80) >> 1) |
                     ((adv & 0x40) << 1) | ((data & 3) << LE_LLID_SHIFT) | ((data & 28) << 6);
    radio->acknowledged = (status >> 8) & 1;
    packet->event_count = frame->event_count;
    packet->channel = frame->last_channel;

    if ((status & 15) == GOOD) {
        if (!receive_allowed(radio, packet)) {
            le_dma_release(packet);
            return;
        }
        if (radio->state == LE_ADVERTISING)
            received_request(radio, packet);
    } else if (status & EMPTY) {
        packet->length = 0;
        packet->header = (packet->header & ~LLID) | CONTINUATION;
    } else {
        le_dma_release(packet);
        return;
    }

    if (radio->callbacks && radio->callbacks->received)
        radio->callbacks->received(radio->context, packet);
    if ((packet->header & LLID) == CONTINUATION && !packet->length) {
        le_dma_release(packet);
        return;
    }
    packet_trim(packet, sizeof *packet + packet->length);
    if ((uintptr_t)packet & 3) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    le_queue_push(&radio->received, &packet->entry);
    le_hold(radio, 3);
}

INTERRUPT void le_rx_irq(void)
{
    for (int index = 0; index < LE_SLOTS; ++index) {
        LeSlot *slot = &le_controller.exchange.slots[index];
        unsigned bit = 1u << (index + 8);
        if (!((LE_PORT->enable & bit) & LE_PORT->pending))
            continue;
        LE_PORT->clear |= bit;
        if (slot->extended)
            continue;
        LeRadio *radio = slot->radio;
        struct LeReceive *previous[] = {radio->rx[0], radio->rx[1]};
        /* The first callback can change the role before the second bank. */
        uint8_t state = radio->state;
        int bank;
        bool ready;
        if (state == LE_CENTRAL || state == LE_PERIPHERAL) {
            bank = radio->frame.rx_toggle & 1;
            ready = le_rx_refill(radio, bank) == 1;
            radio->rx_valid |= 1;
        } else {
            /* During advertising or scanning the toggle has already
             * advanced. If allocation fails, publish a zero DMA offset
             * and still process the packet from the previous buffer. */
            bank = !(radio->frame.rx_toggle & 1);
            volatile uint16_t *pointer =
                bank ? &radio->frame.rx1_pointer : &radio->frame.rx0_pointer;
            struct LeReceive *next = le_rx_alloc(LE_RX_CAPACITY);
            radio->rx[bank] = next;
            *pointer = next ? le_offset(next->payload) : 0;
            ready = true;
        }
        struct LeReceive *packet = previous[bank];
        if (packet && ready)
            le_rx_frame(slot, packet, bank);
        if (state == LE_CENTRAL || state == LE_PERIPHERAL) {
            bank = !bank;
            packet = previous[bank];
            ready = le_rx_refill(radio, bank) == 1;
            if (packet && ready)
                le_rx_frame(slot, packet, bank);
        }
        le_tx_service(slot);
    }
}

static void receive_payload(LeRadio *radio, struct LeReceive *packet)
{
    enum { MIC_SIZE = 4 };
    uint8_t result[16] = {0};
    uint8_t nonce[13];
    uint8_t plain[sizeof *packet + LE_RX_CAPACITY] = {0};
    uint8_t header = packet->llid;
    nonce[0] = radio->rx_counter;
    nonce[1] = radio->rx_counter >> 8;
    nonce[2] = radio->rx_counter >> 16;
    nonce[3] = radio->rx_counter >> 24;
    nonce[4] = radio->rx_counter_high;
    if (radio->state == LE_PERIPHERAL)
        nonce[4] |= 0x80;
    memcpy(nonce + 5, radio->iv, sizeof radio->iv);
    if (++radio->rx_counter == UINT32_MAX) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    packet->length -= MIC_SIZE;
    ccm_transfer(radio->session_key, nonce, &header, 1, plain, packet->length, packet->payload,
                 result, MIC_SIZE, CCM_RECEIVE);
    memcpy(packet->payload, plain, packet->length);
}

void le_rx_deliver(LeRadio *radio, LeDelivery deliver)
{
    struct LeReceive *packet = (struct LeReceive *)le_queue_pop(&radio->received);
    if (!packet)
        return;
    if (radio->rx_enabled && packet->length)
        receive_payload(radio, packet);
    deliver(radio->context, packet);
    /* The HCI transport retains the DMA buffer for both ACL fragment types. */
    unsigned llid = packet->llid;
    if (llid != 1 && llid != 2)
        le_dma_release(packet);
}
