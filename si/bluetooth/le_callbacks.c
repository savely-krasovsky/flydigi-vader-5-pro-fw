#include "bluetooth/le_callbacks.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_disconnect.h"
#include "bluetooth/le_service.h"
#include "bluetooth/le_window.h"
#include "system/fault.h"
#include "system/task_timer.h"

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

static inline void run_due(LeLink *link, ListHead *head, unsigned event)
{
    LIST_FOR_EACH_SAFE(item, head)
    {
        EventAction *pending = (EventAction *)item;
        if (le_instant_passed(pending->event, event)) {
            list_detach(item);
            pending->action(link);
            le_free(pending);
        }
    }
}

static void le_link_event(void *context, unsigned event)
{
    LeLink *link = context;
    if (!link) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    link->event_count = event;
    run_due(link, &link->on_event, event);
    ListHead *head = &link->after_event;
    for (ListHead *item = head->next; item != head; item = item->next) {
        EventAction *pending = (EventAction *)item;
        if (le_instant_passed(pending->event, event)) {
            worker_wake(&le_layer.worker);
            break;
        }
    }
}

const LeCallbacks le_link_callbacks = {
    .received = le_link_received,
    .transmitted = le_link_sent,
    .event = le_link_event,
};

void le_run_pending(LeLink *link)
{
    run_due(link, &link->after_event, link->event_count);
}
