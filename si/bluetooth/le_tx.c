#include "bluetooth/le_submit.h"
#include "bluetooth/le_queue.h"
#include "driver/ccm.h"
#include "system/fault.h"
#include "system/interrupt.h"
#include <string.h>

enum { MIC_SIZE = 4, BUFFER_FREE = 1 };

static void set_more_data(LeRadio *radio, LePacket *packet)
{
    if (radio->data.next == &radio->data)
        packet->header &= ~LE_MORE_DATA;
    else
        packet->header |= LE_MORE_DATA;
}

static void protect_packet(LeRadio *radio, LePacket *packet)
{
    uint8_t nonce[13], result[16], output[LE_MAX_PAYLOAD];
    uint8_t header = (packet->header >> LE_LLID_SHIFT) & 3;
    for (unsigned i = 0; i < 4; ++i)
        nonce[i] = radio->tx_counter >> (8 * i);
    nonce[4] = radio->tx_counter_high;
    if (radio->state == LE_CENTRAL)
        nonce[4] |= 0x80;
    memcpy(nonce + 5, radio->iv, sizeof radio->iv);
    ccm_transfer(radio->session_key, nonce, &header, 1, packet->payload, packet->length, output,
                 result, MIC_SIZE, CCM_TRANSMIT);
    if (++radio->tx_counter == UINT32_MAX) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    memcpy(packet->payload, output, packet->length);
    memcpy(packet->payload + packet->length, result, MIC_SIZE);
    packet->length += MIC_SIZE;
}

void le_tx_refresh(LeSlot *slot, unsigned index, bool available)
{
    enum { DATA_PENDING = 1 << 6 };
    LeRadio *radio = slot->radio;
    LeFrame *frame = &radio->frame;
    LePacket *packet = radio->tx[index];
    if (!available) {
        if (packet && !(packet->header & LE_MORE_DATA)) {
            set_more_data(radio, packet);
            le_prepare_tx(slot, packet, index);
        }
        return;
    }

    if (packet) {
        if (radio->callbacks && radio->callbacks->transmitted)
            radio->callbacks->transmitted(radio->context, packet);
        le_dma_release(radio->tx[index]);
    }
    packet = NULL;
    if (!radio->block_control)
        packet = (LePacket *)le_queue_pop(&radio->control);
    if (!packet && !radio->block_data)
        packet = (LePacket *)le_queue_pop(&radio->data);
    if (!packet) {
        frame->interframe &= ~DATA_PENDING;
        radio->tx[index] = NULL;
        return;
    }
    set_more_data(radio, packet);
    if (radio->tx_enabled)
        protect_packet(radio, packet);
    radio->tx[index] = packet;
    le_prepare_tx(slot, packet, index);
    if (packet->header & LE_MORE_DATA)
        frame->interframe |= DATA_PENDING;
    else
        frame->interframe &= ~DATA_PENDING;
    frame->tx_control[index] &= ~BUFFER_FREE;
    if (packet->sent)
        packet->sent(radio->context);
}

static unsigned tx_status(const LeFrame *frame)
{
    unsigned next = frame->tx_toggle & 1;
    unsigned first = frame->tx_control[0] & BUFFER_FREE;
    unsigned second = frame->tx_control[1] & BUFFER_FREE;
    return next | (first << 1) | (second << 2);
}

void le_tx_service(LeSlot *slot)
{
    LeRadio *radio = slot->radio;
    if (radio->state != LE_CENTRAL && radio->state != LE_PERIPHERAL)
        return;
    critical_enter();
    /* The radio path adds a second barrier before sampling the shared lock. */
    __builtin_pi32v2_csync();
    if (radio->tx_lock == 1) {
        interrupt_unlock();
        return;
    }
    le_set_flag(&radio->tx_lock, 1);
    interrupt_unlock();

    /* Hardware can advance the toggle between the two snapshots. Keep
     * the first one unless the observed transition selects the second. */
    unsigned status = tx_status(&radio->frame);
    unsigned latest = tx_status(&radio->frame);
    switch (status ^ latest) {
        case 1:
        case 3:
        case 7:
            status = latest;
            break;
    }
    unsigned first = status & 1;
    unsigned second = first ^ 1;
    le_tx_refresh(slot, first, (status >> (first + 1)) & 1);
    le_tx_refresh(slot, second, (status >> (second + 1)) & 1);
    le_set_flag(&radio->tx_lock, 0);
}

void le_send_data(LeSlot *slot, uint8_t llid, const uint8_t *payload, int length)
{
    LeRadio *radio = slot->radio;
    LePacket *packet = le_build_packet(radio, NULL, llid, length);
    if (length > UINT8_MAX) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    memcpy(packet->payload, payload, length);
    le_queue_push(&radio->data, &packet->entry);
    le_tx_service(slot);
    le_hold(radio, TX_HOLD);
    le_tx_wake(slot);
}
