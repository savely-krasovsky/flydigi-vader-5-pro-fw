#include "bluetooth/le_window.h"
#include "bluetooth/le_callbacks.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_service.h"
#include "system/fault.h"
#include "system/task_timer.h"

void le_defer_window(LeLink *link)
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
