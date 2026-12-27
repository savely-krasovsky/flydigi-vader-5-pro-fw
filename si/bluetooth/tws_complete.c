#include "bluetooth/tws_transfer.h"
#include "bluetooth/slot_timer.h"
#include <string.h>

#pragma code_seg(".text.classic_tws_code.transfer")
static void tws_data_complete(TransmitPacket *sent)
{
    LmpConnection *link = controller.tws_connection;
    if (!link)
        return;
    uint32_t sequence = sent->payload_header;
    tws_check_rx();
    controller.tws_data.missing_count = 0;
    ListHead *head = &controller.tws_pending;
    for (ListHead *entry = head->next, *next; entry != head; entry = next) {
        ReceivePacket *packet = (ReceivePacket *)entry;
        if (!(packet->tws_flags & TWS_ANNOUNCED))
            break;
        next = entry->next;
        if ((packet->tws_flags & TWS_RETRANSMIT) &&
            (!(packet->tws_flags & TWS_COPIED) || packet->offset < packet->length))
            break;
        if (sequence && packet->tws_sequence > sequence)
            break;
        tws_return_packet(link, entry, next);
    }
    tws_resume_rx();
}

static void reset_transfer(void)
{
    TwsDataState *state = &controller.tws_data;
    memset(state, 0, sizeof *state);
    state->enabled = 1;
}

void tws_data_event(LmpConnection *link, int event, void *context)
{
    (void)link;
    switch (event) {
        case TWS_RESET:
            reset_transfer();
            break;
        case TWS_MORE_DATA:
            tws_data_complete(*(TransmitPacket **)context);
            tws_send_pending(NULL);
            break;
        case TWS_LAST_DATA:
            slot_timer_disable(0);
            tws_data_complete(*(TransmitPacket **)context);
            break;
    }
}

#pragma code_seg()
