#ifndef SI_LE_CALLBACKS_H
#define SI_LE_CALLBACKS_H

#include "sdk/btctrler/le_link.h"
#include "sdk/btctrler/le_service.h"

typedef void (*LeAction)(LeLink *link);

typedef struct {
    ListHead entry;
    LeAction action;
} ReceiveAction;

typedef struct {
    ListHead entry;
    LeAction action;
    unsigned event;
} EventAction;

_Static_assert(sizeof(ReceiveAction) == 12 && offsetof(ReceiveAction, action) == 8,
               "LE receive action");
_Static_assert(sizeof(EventAction) == 16 && offsetof(EventAction, action) == 8 &&
                   offsetof(EventAction, event) == 12,
               "LE event action");

/* A connection fails if the peer has not sent anything by this event. */
enum { LE_ESTABLISHMENT_EVENTS = 6 };

static inline bool le_event_due(unsigned distance)
{
    return !distance || distance >= LE_EVENT_PAST;
}

/* Save the successor before detaching the current action. Both the radio
 * callback and the worker take one snapshot of the 16-bit event counter. */
static inline EventAction *le_next_action(ListHead **cursor)
{
    EventAction *current = (EventAction *)*cursor;
    *cursor = current->entry.next;
    return current;
}

static inline void le_run_due(LeLink *link, ListHead *head, unsigned event)
{
    for (ListHead *item = head->next; item != head;) {
        EventAction *pending = le_next_action(&item);
        if (le_event_due(le_event_distance(pending->event, event))) {
            list_detach(&pending->entry);
            pending->action(link);
            le_free(pending);
        }
    }
}

extern const LeCallbacks le_link_callbacks;
void le_narrow_window(LeLink *link);
void le_apply_channels(LeLink *link);
void le_destroy(LeLink *link);
void le_close(LeLink *link);

#endif
