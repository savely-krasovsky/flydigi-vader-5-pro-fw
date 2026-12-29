#include "driver/boot.h"
#include "driver/charger_detect.h"
#include "driver/p33.h"
#include "apps/gamepad/link/mode.h"
#include "apps/gamepad/settings/settings.h"
#include "apps/gamepad/state/connection_policy.h"
#include "apps/gamepad/state/flags.h"

static void select_action(Group group, Action action)
{
    if (action == ACTION_CONNECT)
        select_wireless(group, PENDING_CONNECT);
    else if (action == ACTION_PAIR)
        select_wireless(group, PENDING_PAIR);
}

void mode_select(Group group, Action action)
{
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
            if (link_flags_test(USB_HOST))
                board_boot_service();
            break;
        case GROUP_WIRED:
            if (charger_input_present())
                policy_set_wired_requested(1);
            break;
        default:
            break;
    }
}

void mode_reset(void)
{
    p33_reset();
}
