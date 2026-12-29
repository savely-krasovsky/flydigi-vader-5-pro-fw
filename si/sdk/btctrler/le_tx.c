#include "sdk/btctrler/le_queue.h"
#include "sdk/btctrler/le_submit.h"
#include "driver/ccm.h"
#include "kernel/assert.h"
#include "kernel/interrupt.h"
#include <string.h>

void le_send_data(LeSlot *slot, uint8_t llid, const uint8_t *payload, int length)
{
    LeRadio *radio = slot->radio;
    LePacket *packet = le_build_packet(radio, NULL, llid, length);
    BR23_ASSERT(length <= UINT8_MAX);
    memcpy(packet->payload, payload, length);
    le_queue_push(&radio->data, &packet->entry);
    le_tx_service(slot);
    le_hold(radio, TX_HOLD);
    le_tx_wake(slot);
}

static void protect_packet(LeRadio *radio, LePacket *packet)
{
    uint8_t result[16] = {0};
    uint8_t nonce[LE_NONCE_SIZE];
    uint8_t output[UINT8_MAX + sizeof result] = {0};
    uint8_t header = packet->llid;
    if (!radio->tx_enabled)
        return;
    nonce[0] = radio->tx_counter;
    nonce[1] = radio->tx_counter >> 8;
    nonce[2] = radio->tx_counter >> 16;
    nonce[3] = radio->tx_counter >> 24;
    nonce[4] = radio->tx_counter_high;
    if (radio->state == LE_CENTRAL)
        nonce[4] |= LE_NONCE_FROM_CENTRAL;
    memcpy(nonce + 5, radio->iv, sizeof radio->iv);
    ccm_transfer(radio->session_key, nonce, &header, 1, packet->payload, packet->length, output,
                 result, LE_MIC_SIZE, CCM_TRANSMIT);
    ++radio->tx_counter;
    BR23_ASSERT(radio->tx_counter != UINT32_MAX);
    memcpy(packet->payload, output, packet->length);
    memcpy(packet->payload + packet->length, result, LE_MIC_SIZE);
    packet->length += LE_MIC_SIZE;
}

void le_tx_refresh(LeSlot *slot, uint8_t index, uint8_t available)
{
    enum { DATA_PENDING = 1 << 6 };
    LeRadio *radio = slot->radio;
    LeFrame *frame = &radio->frame;
    LePacket *packet = radio->tx[index];
    if (!available) {
        if (packet && !packet->more_data) {
            packet->more_data = radio->data.next != &radio->data;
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
    if (!radio->block_data && !packet)
        packet = (LePacket *)le_queue_pop(&radio->data);
    if (!packet) {
        frame->interframe &= ~DATA_PENDING;
        radio->tx[index] = NULL;
        return;
    }
    packet->more_data = radio->data.next != &radio->data;
    protect_packet(radio, packet);
    radio->tx[index] = packet;
    le_prepare_tx(slot, packet, index);
    frame->interframe =
        (frame->interframe & ~DATA_PENDING) | (packet->more_data ? DATA_PENDING : 0);
    volatile uint8_t *control = index ? &frame->tx1_control : &frame->tx0_control;
    *control &= ~LE_BUFFER_FREE;
    if (packet->sent)
        packet->sent(radio->context);
}

/* The same bits by name and as the value that le_tx_service compares. */
enum { TOGGLED = 1, EMPTY0 = 2, EMPTY1 = 4 };

typedef union {
    struct {
        uint8_t bank : 1;
        uint8_t empty0 : 1;
        uint8_t empty1 : 1;
    } bit;
    uint8_t value;
} TxSnapshot;

_Static_assert(sizeof(TxSnapshot) == 1, "LE TX toggle and empty bits");

void le_tx_service(LeSlot *slot)
{
    LeRadio *radio = slot->radio;
    if (radio->state != LE_CENTRAL && radio->state != LE_PERIPHERAL)
        return;
    critical_enter();
    /* Finish pending writes before the lock is read. */
    __builtin_pi32v2_csync();
    if (radio->tx_lock == 1) {
        interrupt_unlock();
        return;
    }
    le_set_flag(&radio->tx_lock, 1);
    interrupt_unlock();

    /* Hardware can advance the toggle between the two snapshots. Keep
     * the first one unless the observed transition selects the second. */
    TxSnapshot samples[2] = {{.value = 0}};
    samples[0].bit.bank = radio->frame.tx_toggle & 1;
    samples[0].bit.empty0 = radio->frame.tx0_control & LE_BUFFER_FREE;
    samples[0].bit.empty1 = radio->frame.tx1_control & LE_BUFFER_FREE;

    samples[1].bit.bank = radio->frame.tx_toggle & 1;
    samples[1].bit.empty0 = radio->frame.tx0_control & LE_BUFFER_FREE;
    samples[1].bit.empty1 = radio->frame.tx1_control & LE_BUFFER_FREE;

    uint8_t selected;
    switch (samples[0].value ^ samples[1].value) {
        case TOGGLED:
        case TOGGLED | EMPTY0:
        case TOGGLED | EMPTY0 | EMPTY1:
            selected = 1;
            break;
        default:
            selected = 0;
            break;
    }
    uint8_t bank = samples[selected].bit.bank;
    uint8_t empty = bank ? samples[selected].bit.empty1 : samples[selected].bit.empty0;
    le_tx_refresh(slot, bank, empty);
    bank ^= 1;
    empty = bank ? samples[selected].bit.empty1 : samples[selected].bit.empty0;
    le_tx_refresh(slot, bank, empty);
    le_set_flag(&radio->tx_lock, 0);
}
