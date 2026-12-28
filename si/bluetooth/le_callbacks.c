#include "bluetooth/le_callbacks.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_disconnect.h"
#include "bluetooth/le_service.h"
#include "bluetooth/le_slot.h"
#include "bluetooth/le_watchdog.h"
#include "bluetooth/le_window.h"
#include "kernel/fault.h"
#include "kernel/task_timer.h"
#include <string.h>

void le_narrow_window(LeLink *link)
{
    if (link->role == 1)
        le_control(link->slot, LE_SET_WINDOW, 50u, 50u + 2 * link->parameters.widening);
    else
        le_control(link->slot, LE_SET_WINDOW, 30u, 0u);
}

void le_apply_channels(LeLink *link)
{
    le_control(link->slot, LE_SET_CHANNELS, link->parameters.channels);
    if (link->role != 1)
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
            if (pending->action == le_connection_failed && pending->event == 6) {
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
    if (((packet->header >> LE_LLID_SHIFT) & 3) != 1 || packet->length)
        worker_wake(&le_layer.worker);
}

static void le_link_sent(void *context, const LePacket *packet)
{
    LeLink *link = context;
    switch (packet->llid) {
        case 1:
        case 2:
            le_count_sent(&link->sent_data);
            break;
        case 3:
            le_count_sent(&link->sent_control);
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
    if (link) {
        link->event_count = event;
        le_run_due(link, &link->on_event, event);
    } else {
        cpu_assert_debug();
    }
    if (after_event_due(link, event))
        worker_wake(&le_layer.worker);
}

const LeCallbacks le_link_callbacks = {
    .received = le_link_received,
    .transmitted = le_link_sent,
    .event = le_link_event,
};

void le_destroy(LeLink *link)
{
    /* Abandon queued callbacks and unfinished ACL transfers in the same
     * order as the controller. The entries own their allocation. */
    LIST_FOR_EACH_SAFE(item, &link->on_receive)
    le_free(list_detach(item));
    LIST_FOR_EACH_SAFE(item, &link->on_event)
    le_free(list_detach(item));
    LIST_FOR_EACH_SAFE(item, &link->after_event)
    le_free(list_detach(item));
    LIST_FOR_EACH_SAFE(item, &link->outstanding)
    le_free(list_detach(item));
    if (link->slot)
        le_slot_close(link->slot);
    list_detach(&link->entry);
    le_layer.handles &= ~(1u << (link->handle & 15));
    --le_layer.count;
    le_free(link);
}

void le_close(LeLink *link)
{
    le_cancel_response(link);
    le_cancel_supervision(link);
    link->read = link->write = 0;
    /* Only the first five bytes are cleared before the link is released. */
    memset(link->procedures, 0, 5);
    le_destroy(link);
}
