#include "bluetooth/le_watchdog.h"
#include "bluetooth/le_callbacks.h"
#include "bluetooth/le_disconnect.h"
#include "bluetooth/le_service.h"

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
        unsigned reason =
            (link->state == LE_ESTABLISHING || link->state == LE_ESTABLISHED) ? 8 : 0x3e;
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
