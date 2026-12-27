#include "bluetooth/le_submit.h"
#include "bluetooth/le_queue.h"
#include "driver/ccm.h"
#include "system/fault.h"
#include "system/interrupt.h"
#include <string.h>

enum { MIC_SIZE = 4, BUFFER_FREE = 1 };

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

/* The controller services both TX banks together in the RF code
 * section. The status switch stays local to this code on PI32v2. */
#pragma code_seg(".text.le.tx")

static void protect_packet(LeRadio *radio, LePacket *packet)
{
    /* The controller clears both DMA buffers even for plaintext frames. */
    uint8_t result[16] = {0};
    uint8_t nonce[13];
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
    *control &= ~BUFFER_FREE;
    if (packet->sent)
        packet->sent(radio->context);
}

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
    TxSnapshot samples[2] = {{.value = 0}};
    samples[0].bit.bank = radio->frame.tx_toggle & 1;
    samples[0].bit.empty0 = radio->frame.tx0_control & BUFFER_FREE;
    samples[0].bit.empty1 = radio->frame.tx1_control & BUFFER_FREE;

    samples[1].bit.bank = radio->frame.tx_toggle & 1;
    samples[1].bit.empty0 = radio->frame.tx0_control & BUFFER_FREE;
    samples[1].bit.empty1 = radio->frame.tx1_control & BUFFER_FREE;

    uint8_t selected;
    switch (samples[0].value ^ samples[1].value) {
        case 1:
        case 3:
        case 7:
            selected = 1;
            break;
        /* Bank 1 changed its empty flag without a toggle. */
        case 6:
        case 4:
            selected = 0;
            break;
        /* Stable samples and all other transitions use the first read. */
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
