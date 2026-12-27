#ifndef SI_LE_CALLBACKS_H
#define SI_LE_CALLBACKS_H

#include "bluetooth/le_link.h"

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

enum { LE_ESTABLISHING = 6, LE_ESTABLISHED = 7, LE_TERMINATED = 8 };

extern const LeCallbacks le_link_callbacks;
void le_narrow_window(LeLink *link);
void le_apply_channels(LeLink *link);
void le_at_event(LeLink *link, LeAction action, unsigned event);
void le_after_event(LeLink *link, LeAction action, unsigned event);
void le_run_pending(LeLink *link);
void le_destroy(LeLink *link);
void le_close(LeLink *link);

#endif
