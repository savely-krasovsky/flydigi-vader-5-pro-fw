/* Allocation and wake-up are short calls from the control path. */
#pragma code_seg(".text.le.submit")

#include "bluetooth/le_submit.h"
#include "bluetooth/le_queue.h"
#include "system/interrupt.h"
#include <string.h>

enum { MIC_SIZE = 4 };

LePacket *le_tx_alloc(unsigned size)
{
    LePacket *packet = le_dma_alloc(true, sizeof *packet + size + MIC_SIZE);
    if (packet)
        memset(packet, 0, sizeof *packet);
    return packet;
}

void le_tx_wake(LeSlot *slot)
{
    LeRadio *radio = slot->radio;
    critical_enter();
    if (radio->latency)
        le_latency_disable(slot);
    interrupt_unlock();
}

void le_send_control(LeSlot *slot, void (*sent)(void *), uint8_t llid, const uint8_t *payload,
                     int length)
{
    LeRadio *radio = slot->radio;
    LePacket *packet = le_build_packet(radio, sent, llid, length);
    memcpy(packet->payload, payload, length);
    le_queue_push(&radio->control, &packet->entry);
    le_hold(radio, TX_HOLD);
    le_tx_wake(slot);
}
