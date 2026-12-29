#include "sdk/btctrler/le_rx.h"
#include "sdk/btctrler/le_adv_radio.h"
#include "sdk/btctrler/le_queue.h"
#include "sdk/btctrler/le_tx.h"
#include "driver/br23.h"
#include "driver/ccm.h"
#include "kernel/assert.h"
#include "kernel/fault.h"
#include <string.h>

struct LeReceive *le_rx_alloc(unsigned size)
{
    struct LeReceive *packet = le_dma_alloc(false, size + sizeof *packet);
    BR23_ASSERT(!packet || !((uintptr_t)packet & 3));
    return packet;
}

uint8_t le_rx_refill(LeRadio *radio, int bank)
{
    volatile uint8_t *control = bank ? &radio->frame.rx1_control : &radio->frame.rx0_control;
    if (!(*control & LE_BUFFER_FREE))
        return false;

    struct LeReceive *packet = le_rx_alloc(LE_RX_CAPACITY);
    radio->rx[bank] = packet;
    if (packet) {
        volatile uint16_t *pointer = bank ? &radio->frame.rx1_pointer : &radio->frame.rx0_pointer;
        *pointer = le_offset(packet->payload);
        *control &= ~LE_BUFFER_FREE;
    }
    return true;
}

void le_peer_address(LeRadio *radio, unsigned kind, const uint8_t address[6])
{
    radio->peer.kind = kind != 0;
    memcpy(radio->peer.address, address, 6);
    radio->frame.target[0] = address[0] | address[1] << 8;
    radio->frame.target[1] = address[2] | address[3] << 8;
    radio->frame.target[2] = address[4] | address[5] << 8;
}

static bool from_peer(const LeRadio *radio, const struct LeReceive *packet)
{
    return radio->peer.kind == packet->tx_random &&
           !memcmp(radio->peer.address, packet->payload, sizeof radio->peer.address);
}

static bool advertiser_accepts(const LeRadio *radio, const struct LeReceive *packet)
{
    switch (packet->type) {
        case ADV_IND:
        case ADV_SCAN_IND:
        case ADV_NONCONN_IND:
        case ADV_DIRECT_IND:
        case SCAN_RSP:
            return false;
        case CONNECT_IND:
            if (!radio->privacy && radio->tx[0]->type == ADV_DIRECT_IND)
                return from_peer(radio, packet);
            return true;
        default:
            return true;
    }
}

static bool initiator_accepts(const LeRadio *radio, const struct LeReceive *packet)
{
    switch (packet->type) {
        case ADV_IND:
        case ADV_NONCONN_IND:
        case SCAN_RSP:
        case ADV_SCAN_IND:
            return from_peer(radio, packet);
        case SCAN_REQ:
        case CONNECT_IND:
            return false;
        case ADV_DIRECT_IND:
            /* The address of the initiator follows that of the advertiser. */
            return radio->privacy ||
                   (radio->local.kind == packet->rx_random &&
                    !memcmp(radio->local.address, packet->payload + sizeof radio->peer.address,
                            sizeof radio->local.address));
        default:
            return true;
    }
}

static bool receive_allowed(LeRadio *radio, const struct LeReceive *packet)
{
    switch (radio->state) {
        case LE_ADVERTISING:
            return advertiser_accepts(radio, packet);
        case LE_SCANNING:
            return packet->type != CONNECT_IND && packet->type != SCAN_REQ;
        case LE_INITIATING:
            return initiator_accepts(radio, packet);
        default:
            return true;
    }
}

static void received_request(LeSlot *slot, const struct LeReceive *packet)
{
    LeRadio *radio = slot->radio;
    if (radio->state != LE_ADVERTISING)
        return;
    switch (packet->type) {
        case SCAN_REQ:
            le_peer_address(radio, packet->tx_random, packet->payload);
            break;
        case CONNECT_IND: {
            /* The next two TX descriptors carry empty data PDUs with
             * alternating sequence numbers. Both advertising buffers
             * are returned before switching to connection callbacks. */
            enum { TX_RANDOM = 4, SEQUENCE = 2 };
            LeFrame *frame = &radio->frame;
            unsigned sequence = (frame->tx_toggle & 1) << SEQUENCE;
            frame->tx0_adv = packet->rx_random << TX_RANDOM;
            frame->tx0_data = sequence | LE_ACL_CONTINUATION;
            frame->tx1_adv = packet->rx_random << TX_RANDOM;
            frame->tx1_data = sequence ^ (1 << SEQUENCE | LE_ACL_CONTINUATION);
            radio->tx_sequence = 0;
            le_dma_release(radio->tx[0]);
            le_dma_release(radio->tx[1]);
            radio->tx[0] = radio->tx[1] = NULL;
            break;
        }
        default:
            cpu_assert_debug();
    }
}

void le_rx_frame(LeSlot *slot, struct LeReceive *packet, uint8_t bank)
{
    /* The low half of the status is the result of the reception. */
    enum { RESULT = 15, GOOD = 1, EMPTY = 4 | 8, ACKNOWLEDGED = 8 };
    enum { RX_RANDOM = 7, TX_RANDOM = 6 };
    enum { LENGTH = 8, MORE_DATA = 4, SEQUENCE = 3, NEXT_SEQUENCE = 2 };
    LeRadio *radio = slot->radio;
    LeFrame *frame = &radio->frame;
    int adv = bank ? frame->rx1_adv : frame->rx0_adv;
    int data = bank ? frame->rx1_data : frame->rx0_data;
    int status = bank ? frame->rx1_status : frame->rx0_status;
    int result = status & RESULT;

    packet->type = adv & LE_TYPE;
    packet->rx_random = adv >> RX_RANDOM;
    packet->tx_random = adv >> TX_RANDOM;
    packet->more_data = data >> MORE_DATA;
    packet->length = data >> LENGTH;
    packet->llid = data & 3;
    packet->sequence = data >> SEQUENCE;
    packet->next_sequence = data >> NEXT_SEQUENCE;
    radio->acknowledged = (status >> ACKNOWLEDGED) & 1;
    packet->event_count = frame->event_count;
    packet->channel = frame->last_channel;

    /* The controller reports two distinct empty receive results. Both
     * reach the completion callback as empty continuation PDUs. */
    if (result == GOOD) {
        if (!receive_allowed(radio, packet)) {
            le_dma_release(packet);
            return;
        }
        received_request(slot, packet);
    } else if (result & EMPTY) {
        packet->length = 0;
        packet->llid = LE_ACL_CONTINUATION;
    } else {
        le_dma_release(packet);
        return;
    }

    if (radio->callbacks && radio->callbacks->received)
        radio->callbacks->received(radio->context, packet);
    if (packet->llid == LE_ACL_CONTINUATION && !packet->length) {
        le_dma_release(packet);
        return;
    }
    packet = packet_trim(packet, sizeof *packet + packet->length);
    BR23_ASSERT(!((uintptr_t)packet & 3));
    BR23_ASSERT(packet);
    le_queue_push(&radio->received, &packet->entry);
    le_hold(radio, 3);
}

INTERRUPT void le_rx_irq(void)
{
    for (int index = 0; index < LE_SLOTS; ++index) {
        LeSlot *slot = &le_controller.exchange.slots[index];
        unsigned bit = 1u << (index + LE_RX_INTERRUPT);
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
    uint8_t result[16] = {0};
    uint8_t nonce[LE_NONCE_SIZE];
    uint8_t plain[sizeof *packet + LE_RX_CAPACITY] = {0};
    uint8_t header = packet->llid;
    nonce[0] = radio->rx_counter;
    nonce[1] = radio->rx_counter >> 8;
    nonce[2] = radio->rx_counter >> 16;
    nonce[3] = radio->rx_counter >> 24;
    nonce[4] = radio->rx_counter_high;
    if (radio->state == LE_PERIPHERAL)
        nonce[4] |= LE_NONCE_FROM_CENTRAL;
    memcpy(nonce + 5, radio->iv, sizeof radio->iv);
    ++radio->rx_counter;
    BR23_ASSERT(radio->rx_counter != UINT32_MAX);
    packet->length -= LE_MIC_SIZE;
    ccm_transfer(radio->session_key, nonce, &header, 1, plain, packet->length, packet->payload,
                 result, LE_MIC_SIZE, CCM_RECEIVE);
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
    if (llid != LE_ACL_CONTINUATION && llid != LE_ACL_FIRST)
        le_dma_release(packet);
}
