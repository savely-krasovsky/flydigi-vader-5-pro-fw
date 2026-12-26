#include "bluetooth/le_callbacks.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_disconnect.h"
#include "bluetooth/le_service.h"
#include "bluetooth/le_slot.h"
#include "bluetooth/le_watchdog.h"
#include "system/fault.h"
#include "system/task_timer.h"
#include <string.h>

typedef struct {
    ListHead entry;
    LeAction action;
} ReceiveAction;

typedef struct {
    ListHead entry;
    LeAction action;
    unsigned event;
} EventAction;

_Static_assert(sizeof(ReceiveAction) == 12 && sizeof(EventAction) == 16, "LE deferred callbacks");

static void le_narrow_window(LeLink *link)
{
    if (link->role == 1)
        le_control(link->slot, LE_SET_WINDOW, 50u, 50u + 2 * link->parameters.widening);
    else
        le_control(link->slot, LE_SET_WINDOW, 30u, 0u);
}

static void le_defer_window(LeLink *link)
{
    ReceiveAction *request = le_alloc_checked(sizeof *request);
    if (!request) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    request->action = le_narrow_window;
    list_add_tail(&request->entry, &link->on_receive);
}

void le_apply_update(LeLink *link)
{
    le_control(link->slot, LE_UPDATE_CONNECTION, &link->parameters);
    le_control(link->slot, LE_BLOCK_CONTROL, 0u);
    if (link->pending & 1) {
        link->pending &= ~1u;
        le_defer_window(link);
    }
    if (link->supervision_timer)
        timer_modify(link->supervision_timer, link->parameters.timeout * 10);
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
        for (ListHead *item = head->next, *next; item != head; item = next) {
            EventAction *pending = (EventAction *)item;
            next = item->next;
            if (pending->action == le_connection_failed && pending->event == 6) {
                le_free(list_detach(item));
            }
        }
        le_defer_window(link);
    }
    if (link->supervision_timer)
        timer_restart(link->supervision_timer);
    head = &link->on_receive;
    for (ListHead *item = head->next, *next; item != head; item = next) {
        ReceiveAction *pending = (ReceiveAction *)item;
        next = item->next;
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
    unsigned llid = (packet->header >> LE_LLID_SHIFT) & 3;
    if (llid == 1 || llid == 2)
        le_count_sent(&link->sent_data);
    else if (llid == 3)
        le_count_sent(&link->sent_control);
    worker_wake(&le_layer.worker);
}

static void run_due(LeLink *link, ListHead *head, unsigned event)
{
    for (ListHead *item = head->next, *next; item != head; item = next) {
        EventAction *pending = (EventAction *)item;
        next = item->next;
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

static void schedule(ListHead *head, LeAction action, unsigned event)
{
    EventAction *request = le_alloc_checked(sizeof *request);
    if (!request) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    request->action = action;
    request->event = event;
    list_add_tail(&request->entry, head);
}

void le_at_event(LeLink *link, LeAction action, unsigned event)
{
    schedule(&link->on_event, action, event);
}

void le_after_event(LeLink *link, LeAction action, unsigned event)
{
    schedule(&link->after_event, action, event);
}

static void release_queue(ListHead *head)
{
    while (head->next != head) {
        ListHead *item = head->next;
        le_free(list_detach(item));
    }
}

void le_destroy(LeLink *link)
{
    release_queue(&link->on_receive);
    release_queue(&link->on_event);
    release_queue(&link->after_event);
    release_queue(&link->outstanding);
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
