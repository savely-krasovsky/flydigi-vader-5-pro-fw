#include "sdk/btctrler/le_watchdog.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/hci_command.h"
#include "sdk/btctrler/le_disconnect.h"
#include "sdk/btctrler/le_service.h"
#include "kernel/assert.h"

void le_cancel_supervision(LeLink *link)
{
    if (link->supervision_timer) {
        le_timer_cancel(link->supervision_timer);
        link->supervision_timer = 0;
    }
}

void le_supervision_expired(void *context)
{
    LeLink *link = context;
    if (link) {
        le_cancel_supervision(link);
        unsigned reason = link->state == LE_ESTABLISHING || link->state == LE_ESTABLISHED
                              ? HCI_CONNECTION_TIMEOUT
                              : HCI_FAILED_TO_ESTABLISH;
        le_disconnected(link, reason);
    }
}

void le_cancel_response(LeLink *link)
{
    if (link->response_timer) {
        le_timer_cancel(link->response_timer);
        link->response_timer = 0;
    }
}

static inline void schedule(ListHead *head, LeAction action, unsigned event)
{
    EventAction *request = le_alloc_checked(sizeof *request);
    BR23_ASSERT(request);
    request->action = action;
    request->event = event;
    le_add_tail(&request->entry, head);
}

/* Run the action in the interrupt of this event. */
void le_at_event(LeLink *link, LeAction action, unsigned event)
{
    schedule(&link->on_event, action, event);
}

/* Run the action in the worker, after this event. */
void le_after_event(LeLink *link, LeAction action, unsigned event)
{
    schedule(&link->after_event, action, event);
}
