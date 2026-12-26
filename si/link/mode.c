#include "link/mode.h"
#include "driver/board_power.h"
#include "reconstruction/ram.h"

/* Both update requests reach the same empty board callback in 3.6.0.5. */
void mode_update(UpdateMode mode)
{
    (void)mode;
}

static inline void select_action(Group group, Action action)
{
    if (action == ACTION_CONNECT)
        select_wireless(group, PENDING_CONNECT);
    else if (action == ACTION_PAIR)
        select_wireless(group, PENDING_PAIR);
}

void mode_select(Group group, Action action)
{
    const volatile Controller *pad = &controller;
    switch (group) {
        case GROUP_SWITCH:
            select_action(GROUP_SWITCH, action);
            break;
        case GROUP_BLUETOOTH:
            select_action(GROUP_BLUETOOTH, action);
            break;
        case GROUP_FLASHPLAY:
            select_action(GROUP_FLASHPLAY, action);
            break;
        case GROUP_SERVICE:
            if (pad->flags & USB_HOST)
                board_boot_service();
            break;
        case GROUP_WIRED:
            if (pad->input_power)
                controller.wired_requested = 1;
            break;
    }
}
