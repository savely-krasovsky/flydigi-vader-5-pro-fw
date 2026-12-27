#include "bluetooth/le_callbacks.h"
#include "bluetooth/le_service.h"
#include "bluetooth/le_slot.h"
#include "bluetooth/le_watchdog.h"
#include <string.h>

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
