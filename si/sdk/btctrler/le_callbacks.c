#include "sdk/btctrler/le_callbacks.h"
#include "sdk/btctrler/le_config.h"
#include "sdk/btctrler/le_control.h"
#include "sdk/btctrler/le_disconnect.h"
#include "sdk/btctrler/le_service.h"
#include "sdk/btctrler/le_slot.h"
#include "sdk/btctrler/le_watchdog.h"
#include "sdk/btctrler/le_window.h"
#include "kernel/assert.h"
#include "kernel/task_timer.h"
#include <string.h>

void le_narrow_window(LeLink *link)
{
    enum { WINDOW_LEAD_US = 50, WINDOW_US = 50, CENTRAL_LEAD_US = 30 };
    if (link->role == LE_ROLE_PERIPHERAL)
        le_control(link->slot, LE_SET_WINDOW, WINDOW_LEAD_US,
                   WINDOW_US + 2 * link->parameters.widening);
    else
        le_control(link->slot, LE_SET_WINDOW, CENTRAL_LEAD_US, 0u);
}

void le_apply_channels(LeLink *link)
{
    le_control(link->slot, LE_SET_CHANNELS, link->parameters.channels);
    if (link->role != LE_ROLE_PERIPHERAL)
        le_control(link->slot, LE_BLOCK_CONTROL, 0u);
}

static void le_link_received(void *context, struct LeReceive *packet)
{
    LeLink *link = context;
    ListHead *head = &link->after_event;
    if (link->state == LE_ESTABLISHING) {
        link->state = LE_ESTABLISHED;
        LIST_FOR_EACH_SAFE(item, head)
        {
            EventAction *pending = (EventAction *)item;
            if (pending->action == le_connection_failed &&
                pending->event == LE_ESTABLISHMENT_EVENTS) {
                le_free(list_detach(item));
            }
        }
        le_defer_window(link);
    }
    if (link->supervision_timer)
        timer_restart(link->supervision_timer);
    head = &link->on_receive;
    LIST_FOR_EACH_SAFE(item, head)
    {
        ReceiveAction *pending = (ReceiveAction *)item;
        list_detach(item);
        pending->action(link);
        le_free(pending);
    }
    if (le_has_content(packet))
        worker_wake(&le_layer.worker);
}

static void le_link_sent(void *context, const LePacket *packet)
{
    LeLink *link = context;
    switch (packet->llid) {
        case LE_ACL_CONTINUATION:
        case LE_ACL_FIRST:
            le_count_sent(&link->sent_data);
            break;
        case LE_CONTROL_LLID:
            le_count_sent(&link->sent_control);
            break;
        default:
            break;
    }
    worker_wake(&le_layer.worker);
}

static bool after_event_due(const LeLink *link, unsigned event)
{
    const ListHead *head = &link->after_event;
    for (const ListHead *item = head->next; item != head; item = item->next) {
        const EventAction *pending = (const EventAction *)item;
        if (le_event_due(le_event_distance(pending->event, event)))
            return true;
    }
    return false;
}

static void le_link_event(void *context, unsigned event)
{
    LeLink *link = context;
    BR23_ASSERT(link);
    link->event_count = event;
    le_run_due(link, &link->on_event, event);
    if (after_event_due(link, event))
        worker_wake(&le_layer.worker);
}

const LeCallbacks le_link_callbacks = {
    .received = le_link_received,
    .transmitted = le_link_sent,
    .event = le_link_event,
};

static void free_entries(ListHead *head)
{
    LIST_FOR_EACH_SAFE(item, head)
    {
        le_free(list_detach(item));
    }
}

void le_destroy(LeLink *link)
{
    free_entries(&link->on_receive);
    free_entries(&link->on_event);
    free_entries(&link->after_event);
    free_entries(&link->outstanding);
    if (link->slot)
        le_slot_close(link->slot);
    list_detach(&link->entry);
    le_layer.handles &= ~(1u << (link->handle & (LE_HANDLES - 1)));
    --le_layer.count;
    le_free(link);
}

void le_close(LeLink *link)
{
    le_cancel_response(link);
    le_cancel_supervision(link);
    link->read = link->write = 0;
    /* This clears as many bytes as there are slots, which does no harm: the
     * link is freed next. */
    memset(link->procedures, 0, LE_PROCEDURE_SLOTS);
    le_destroy(link);
}
