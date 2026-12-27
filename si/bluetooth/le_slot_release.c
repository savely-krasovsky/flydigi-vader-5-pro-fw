/* The slot release path uses short calls between its three entries. */
#pragma code_seg(".text.le.slot")

#include "bluetooth/le_slot.h"
#include "bluetooth/le_service.h"
#include "bluetooth/le_queue.h"
#include "bluetooth/radio_sleep.h"
#include "system/heap.h"

void le_cancel_power(LeSlot *slot)
{
    ListHead *request = slot->power_control;
    if (request) {
        radio_rearm_sleep();
        list_unlink(request);
        free(request);
        slot->power_control = NULL;
    }
}

void le_radio_free(LeRadio *radio)
{
    if (radio)
        radio->in_use = 0;
}

void le_slot_close(LeSlot *slot)
{
    LeRadio *radio = slot->radio;
    le_cancel_power(slot);
    le_disable(slot);
    le_dma_release(radio->tx[1]);
    le_dma_release(radio->tx[0]);
    radio->tx[0] = radio->tx[1] = NULL;
    le_dma_release(radio->rx[1]);
    le_dma_release(radio->rx[0]);
    radio->rx[0] = radio->rx[1] = NULL;
    le_queue_clear(&radio->data);
    le_queue_clear(&radio->control);
    le_queue_clear(&radio->received);
    if (slot->radio) {
        le_release(slot->radio->registers);
        uint8_t instance = slot - le_controller.exchange.slots;
        le_controller.exchange.instances[instance] = 0;
        --le_controller.active_slots;
        le_radio_free(slot->radio);
        slot->radio = NULL;
    }
    /* Closing a connection lets the paused scan or initiator run again. */
    for (unsigned i = 0; i < LE_INSTANCES; ++i) {
        if (!le_controller.exchange.instances[i])
            continue;
        LeSlot *other = &le_controller.exchange.slots[i];
        LeRadio *peer = other->radio;
        if ((peer->state == LE_SCANNING && peer->substate == 1) ||
            (peer->state == LE_INITIATING && peer->substate == 1)) {
            le_resume(other);
            return;
        }
    }
}
