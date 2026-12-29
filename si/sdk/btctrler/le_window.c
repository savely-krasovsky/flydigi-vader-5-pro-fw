#include "sdk/btctrler/le_window.h"
#include "sdk/btctrler/le_callbacks.h"
#include "sdk/btctrler/le_control.h"
#include "sdk/btctrler/le_service.h"
#include "kernel/assert.h"
#include "kernel/task_timer.h"

void le_defer_window(LeLink *link)
{
    ReceiveAction *request = le_alloc_checked(sizeof *request);
    BR23_ASSERT(request);
    request->action = le_narrow_window;
    le_add_tail(&request->entry, &link->on_receive);
}

void le_apply_update(LeLink *link)
{
    enum { UPDATE = 1 };
    le_control(link->slot, LE_UPDATE_CONNECTION, &link->parameters);
    le_control(link->slot, LE_BLOCK_CONTROL, 0u);
    if (link->pending & UPDATE)
        link->pending &= ~UPDATE;
    le_defer_window(link);
    if (link->supervision_timer)
        timer_modify(link->supervision_timer, link->parameters.timeout * LE_TIMEOUT_MS);
}
