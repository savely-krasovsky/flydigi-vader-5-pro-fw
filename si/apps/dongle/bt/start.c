#include "bt/start.h"
#include "bt/link.h"
#include "task_state.h"
#include "base/state.h"
#include "app_charge.h"
#include "input/gamepad.h"
#include "state/connection_policy.h"
#include "lighting/indicator.h"
#include "state/mode_state.h"
#include "state/peers.h"
#include "settings/settings.h"
#include "system/os/os_api.h"
#include <stdbool.h>

/* Restore the link without setting CONNECT_REQUEST. */
enum { RESUME_LINK = 2 };
/* PeersState.option of the alternate peer. */
enum { ALTERNATE_OPTION = 10 };
/* Home was held for this long before its release. */
enum { PRESS_TICKS = 3 };

/* The action of the stored mode record that this start has taken. */
MODULE_STATE uint8_t restored_action;

static void restore_connection(bool request)
{
    switch (mode_state()->mode) {
        case MODE_FIXED_CLOCK:
            indicator_set_profile_mask(LIGHT_FIRST);
            break;
        case MODE_BLUETOOTH:
            indicator_set_profile_mask(LIGHT_FIRST_TWO);
            break;
        case MODE_SWITCH:
            indicator_set_profile_mask(LIGHT_ALL);
            break;
        case MODE_FLASHPLAY:
            indicator_set_profile_mask(LIGHT_ALL);
            flashplay_profile()->connect = LE_CONNECT_KNOWN;
            break;
        default:
            break;
    }
    task_set_mode_delay(0);
    if (request)
        mode_state_set_flags(mode_state()->flags | CONNECT_REQUEST);
    link_request(false);
    mode_state_set_pending(PENDING_CONNECT);
    link_post(BT_CONNECT);
}

static void restore_pairing(void)
{
    bool flashplay = false;
    switch (mode_state()->mode) {
        case MODE_FIXED_CLOCK:
            if (peers_state()->alternate) {
                peers_set_option(ALTERNATE_OPTION);
                indicator_set_profile_mask(LIGHT_SECOND);
            } else {
                indicator_set_profile_mask(LIGHT_FIRST);
            }
            break;
        case MODE_BLUETOOTH:
            indicator_set_profile_mask(LIGHT_FIRST_TWO);
            break;
        case MODE_SWITCH:
            indicator_set_profile_mask(LIGHT_ALL);
            break;
        case MODE_FLASHPLAY:
            /* A restored Flashplay pairing reasserts the active transport. */
            mode_state_set_mode(MODE_FLASHPLAY);
            indicator_set_profile_mask(LIGHT_ALL);
            flashplay_profile()->pair = 1;
            flashplay_profile()->connect = LE_CONNECT_PAIR;
            flashplay = true;
            break;
        default:
            break;
    }
    if (!flashplay)
        policy_set_wireless_selected(1);
    link_request(true);
    mode_state_set_pending(PENDING_PAIR);
    link_post(BT_PAIR);
}

static void select_startup(void)
{
    if (gamepad_state()->buttons & (1u << PAD_HOME)) {
        if (link_pairing_held())
            policy_set_wireless_selected(1);
        if (connection_policy()->wireless_selected == 1) {
            link_request(true);
            mode_state_set_pending(PENDING_PAIR);
            link_post(BT_PAIR);
        }
    } else if (task_state()->mode_delay >= PRESS_TICKS) {
        task_set_mode_delay(0);
        mode_state_set_flags(mode_state()->flags | CONNECT_REQUEST);
        link_request(false);
        mode_state_set_pending(PENDING_CONNECT);
        if (mode_state()->mode == MODE_FLASHPLAY)
            flashplay_profile()->connect = LE_CONNECT_KNOWN;
        else
            flashplay_profile()->connect = 0;
        link_post(BT_CONNECT);
    } else if (charger_input_present() && !mode_state()->pending) {
        mode_state_set_mode(MODE_SWITCH);
        mode_state_set_pending(IDLE_MODE);
        link_post(BT_CABLE);
    }
}

void bluetooth_start(void)
{
    restored_action = 0;
    const ModeRecord *saved = settings_load_mode();
    if (saved) {
        mode_state_set_mode(saved->mode);
        restored_action = saved->action;
        settings_clear_mode();
        switch (restored_action) {
            case PENDING_PAIR:
                restore_pairing();
                break;
            case PENDING_CONNECT:
                restore_connection(true);
                break;
            case RESUME_LINK:
                restore_connection(false);
                break;
            default:
                break;
        }
    } else {
        select_startup();
    }
    os_time_dly(1);
    if (!mode_state()->pending)
        link_post(BT_START);
}
