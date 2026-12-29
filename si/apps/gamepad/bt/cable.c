#include "apps/gamepad/bt/cable.h"
#include "apps/gamepad/bt/link.h"
#include "apps/gamepad/task_state.h"
#include "include_lib/btstack/hci.h"
#include "driver/br23.h"
#include "apps/gamepad/include/buttons.h"
#include "driver/charger_detect.h"
#include "driver/shutdown.h"
#include "apps/gamepad/input/gamepad.h"
#include "kernel/task.h"
#include "apps/gamepad/link/mode.h"
#include "apps/gamepad/state/cable.h"
#include "system/connection.h"
#include "apps/gamepad/state/connection_policy.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/lighting/indicator.h"
#include "apps/gamepad/state/mode_state.h"
#include "apps/gamepad/state/peers.h"
#include "apps/gamepad/settings/settings.h"
#include "apps/gamepad/usb/hid.h"

/* Home was held for this long before its release. */
enum { PRESS_TICKS = 2 };
enum { SUSPEND_TICKS = 2, VENDOR_DETACH_TICKS = 10 };

static void save_and_reset(PendingMode action)
{
    records_save_mode(action);
    task_delay(1);
    mode_reset();
}

static void leave_usb(void)
{
    cable_set_linked(0);
    board_disconnect_usb();
    link_flags_clear(USB_HOST);
    link_flags_clear(PEER_LINKED);
    indicator_set_mode(INDICATOR_PAUSED);
    link_flags_set(CABLE_PRESENT);
}

static void cable_removed(void)
{
    if (!cable_state()->linked)
        return;
    if (mode_state()->mode == MODE_SWITCH) {
        if (report_flags_test(SWITCH_DETACH) || report_flags_test(SWITCH_SUSPEND)) {
            report_flags_clear(SWITCH_DETACH);
            report_flags_clear(SWITCH_SUSPEND);
            task_delay(SUSPEND_TICKS);
            link_queue_power_off();
            return;
        }
        if (link_flags_test(RESUME_CLASSIC) || !mode_state()->hold) {
            link_flags_clear(RESUME_CLASSIC);
            mode_state_set_pending(PENDING_CONNECT);
            save_and_reset(PENDING_CONNECT);
            return;
        }
        if (cable_state()->phase < CABLE_CONFIRMED) {
            task_delay(1);
            mode_reset();
            return;
        }
        leave_usb();
        /* The Switch path samples the vendor session twice after detach. */
        if (link_flags_test(VENDOR_SESSION)) {
            if (link_flags_test(VENDOR_SESSION)) {
                task_delay(VENDOR_DETACH_TICKS);
                mode_reset();
            }
        }
    } else {
        leave_usb();
    }
    mode_state_set_pending(PENDING_CONNECT);
    link_post(BT_CONNECT);
}

static void cable_button(void)
{
    if (mode_state()->mode != MODE_FIXED_CLOCK && mode_state()->mode != MODE_SWITCH &&
        mode_state()->mode != MODE_BLUETOOTH && mode_state()->mode != MODE_FLASHPLAY)
        return;
    mode_state_set_flags(gamepad_state()->buttons);
    if (gamepad_state()->buttons & (1u << PAD_HOME)) {
        if (link_pairing_held())
            policy_set_wireless_selected(1);
        if (connection_policy()->wireless_selected == 1) {
            link_request(true);
            save_and_reset(PENDING_PAIR);
        }
    } else if (task_state.mode_delay >= PRESS_TICKS) {
        task_state.mode_delay = 0;
        mode_state_set_flags(mode_state()->flags | CONNECT_REQUEST);
        link_request(false);
        save_and_reset(PENDING_CONNECT);
    } else if (charger_input_present()) {
        /* SI samples the port once more while the key is down. */
        if (!(GPIO_A->input & WAKE_PIN))
            (void)GPIO_A->input;
        if (!mode_state()->pending) {
            mode_state_set_mode(MODE_SWITCH);
            mode_state_set_pending(IDLE_MODE);
            link_post(BT_CABLE);
        }
    }
}

void cable_tick(void)
{
    profiles_save();
    if (!charger_input_present()) {
        cable_removed();
        return;
    }
    task_delay(1);
    if (!cable_state()->linked) {
        cable_button();
    } else if (link_flags_test(USB_HOST)) {
        policy_set_wired_requested(0);
        indicator_set_mode(INDICATOR_RUNNING);
        if (mode_state()->mode == MODE_SWITCH && cable_state()->phase >= CABLE_CONFIRMED &&
            report_flags_test(SWITCH_DETACH) && (gamepad_state()->buttons & (1u << PAD_HOME))) {
            cable_set_linked(0);
            board_disconnect_usb();
            report_flags_clear(SWITCH_DETACH);
            link_flags_clear(USB_HOST);
            link_flags_clear(PEER_LINKED);
            link_flags_set(CABLE_PRESENT);
            mode_state_set_pending(PENDING_CONNECT);
            link_post(BT_CONNECT);
        }
    }
    if (mode_state()->pending == IDLE_MODE)
        link_post(BT_CABLE);
}

void cable_check(void)
{
    if (charger_active())
        link_flags_set(CABLE_PRESENT);
    else
        link_flags_clear(USB_HOST);
    if (!link_flags_test(USB_HOST) || !link_flags_test(PEER_LINKED))
        return;
    if (mode_state()->mode == MODE_SWITCH && cable_state()->phase < CABLE_CONFIRMED)
        return;
    bluetooth_disconnect();
    policy_set_wireless_ready(0);
    connection_set_hid_ready(0);
    connection_set_disconnect_pending(0);
    task_state.service_time = 0;
    policy_set_wired_requested(0);
    report_flags_clear(SWITCH_DETACH);
    mode_state_set_pending(IDLE_MODE);
    link_post(BT_CABLE);
}
