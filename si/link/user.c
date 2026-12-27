#include "link/user.h"
#include "link/bluetooth.h"
#include "bluetooth/hci.h"
#include "bluetooth/random_page.h"
#include "driver/br23.h"
#include "input/battery.h"
#include "input/gamepad.h"
#include "input/motion.h"
#include "lighting/render.h"
#include "reconstruction/ram.h"
#include "system/message.h"
#include "system/task_config.h"

enum {
    USER_START = 0x400001,
    USER_TICK = 0x400003,
    USER_STOP = 0x400007,
    CHARGE_PIN = 1u << 8,
    CHARGE_FULL_LEVEL = 2,
    INDICATOR_DISABLED = 1u << 25,
    USER_MESSAGE_WORDS = 8,
    RETRY_DELAY = 40,
    RECONNECT_PERIOD = 100,
    RECONNECT_WINDOW = 600,
};

/* The board's indicator hook samples the shared report and link flags
 * without driving a local LED on this model. */
void indicator_refresh(void)
{
    const volatile Controller *pad = &controller;
    if (!(pad->report_flags & (1u << 9)))
        (void)pad->flags;
}

static void toggle_indicator(void)
{
    controller.indicator_reverse = !controller.indicator_reverse;
    if (controller.indicator_reverse)
        indicator_refresh();
}

static void indicator_tick(void)
{
    /* The radio can change link state between the disable, connection
     * and idle checks. Each check samples the shared flags. */
    const volatile Controller *pad = &controller;
    ++controller.indicator_ticks;
    if (pad->flags & INDICATOR_DISABLED)
        return;
    ++controller.indicator_time;
    if (controller.pending_mode == WAKE_MODE || (controller.indicator_mode & 1))
        return;

    if (!(pad->flags & PEER_LINKED)) {
        if (controller.pending_mode == IDLE_MODE && !(pad->flags & PEER_LINKED)) {
            if (controller.charge_active && controller.charge_level != CHARGE_FULL_LEVEL &&
                controller.indicator_ticks >= 51) {
                controller.indicator_ticks = 0;
                controller.indicator_reverse = !controller.indicator_reverse;
            }
            return;
        }
        if (controller.indicator_ticks <= controller.indicator_period)
            return;
        controller.indicator_ticks = 0;
        if (controller.mode != MODE_SWITCH) {
            toggle_indicator();
        } else if (controller.indicator_reverse) {
            controller.indicator_mask >>= 1;
            if (!controller.indicator_mask) {
                controller.indicator_mask = 2;
                controller.indicator_reverse = 0;
            }
        } else {
            controller.indicator_mask <<= 1;
            if (controller.indicator_mask == 16) {
                controller.indicator_mask = 4;
                controller.indicator_reverse = 1;
            }
        }
        return;
    }

    if (controller.charge_active) {
        if (controller.charge_level == CHARGE_FULL_LEVEL)
            indicator_refresh();
        else if (controller.indicator_ticks >= 51) {
            controller.indicator_ticks = 0;
            toggle_indicator();
        }
    } else if (controller.profile_mask < 16) {
        if (controller.battery_level > 1)
            indicator_refresh();
        else if (controller.indicator_ticks >= 26) {
            controller.indicator_ticks = 0;
            controller.indicator_reverse = !controller.indicator_reverse;
            if (!controller.indicator_reverse)
                indicator_refresh();
        }
    } else if (controller.indicator_ticks >= 26) {
        controller.indicator_ticks = 0;
        toggle_indicator();
    }
}

/* The newly armed duration is visible before its first tick. Count that
 * tick against the local duration even if a notification updates the
 * shared delay in the meantime. */
static uint8_t retry_timeout(void)
{
    volatile uint8_t *delay = &controller.retry_delay;
    /* A radio callback can update the retry state. Choose the action before
     * calling out and restart the timer for the selected phase afterwards. */
    switch (controller.retry_phase) {
        case RETRY_CONNECT:
            if (controller.retry_ticks && !--controller.retry_ticks) {
                bluetooth_disconnect();
                controller.flags |= RETRY_DISCONNECT;
                controller.retry_phase = 0;
                controller.retry_action = RETRY_PAGE;
                *delay = RETRY_DELAY;
                return RETRY_DELAY;
            }
            break;
        case RETRY_PAGE:
            if (controller.retry_ticks && !--controller.retry_ticks) {
                bluetooth_connect();
                controller.retry_phase = RETRY_CONNECT;
                controller.retry_ticks = 0;
            }
            break;
        case RETRY_WAIT:
            if (controller.retry_ticks && !--controller.retry_ticks &&
                !(controller.disconnect_pending & 1)) {
                bluetooth_disconnect();
                controller.flags |= RETRY_DISCONNECT;
                controller.retry_action = RETRY_CONNECT;
                *delay = RETRY_DELAY;
                controller.retry_phase = 0;
                return RETRY_DELAY;
            }
            break;
    }
    return *delay;
}

/* The HCI event handler can replace the peer during paging. Read
 * the low two LAP bytes first, then the remaining four address bytes. */
static void read_page_address(uint8_t *peer)
{
    const volatile uint8_t *address = controller.peer_address;
    uint8_t lap_low = address[5], lap_mid = address[4];
    peer[0] = lap_low;
    peer[1] = lap_mid;

    uint8_t lap_high = address[3], uap = address[2];
    uint8_t nap_low = address[1], nap_high = address[0];
    peer[2] = lap_high;
    peer[3] = uap;
    peer[4] = nap_low;
    peer[5] = nap_high;
}

static void switch_retry(uint8_t *peer)
{
    if (controller.mode != MODE_SWITCH || controller.mode_request == INCOMING_CONNECTION)
        return;

    uint8_t delay = retry_timeout();
    if (!delay)
        return;
    controller.retry_delay = --delay;
    if (delay)
        return;
    if (controller.retry_action == RETRY_PAGE) {
        controller.mode_flags |= CONNECT_REQUEST;
        read_page_address(peer);
        radio_random_page(peer, 1000);
        controller.retry_phase = RETRY_PAGE;
        controller.retry_ticks = 150;
    } else {
        bluetooth_connect();
        controller.retry_phase = RETRY_CONNECT;
        controller.retry_ticks = 400;
    }
}

static void charge_tick(void)
{
    if (!controller.charge_active) {
        controller.charge_level = 0;
    } else if (!(GPIO_A->input & CHARGE_PIN)) {
        if (controller.charge_samples)
            --controller.charge_samples;
        else
            controller.charge_level = 1;
    } else if (++controller.charge_samples >= 10) {
        controller.charge_samples = 10;
        controller.charge_level = CHARGE_FULL_LEVEL;
    }
}

static void service_tick(void)
{
    if (++controller.service_divider < 10)
        return;
    controller.service_divider = 0;
    ++controller.service_time;
    uint16_t elapsed = ++controller.reconnect_time;
    if (controller.pending_mode == RECONNECT_MODE) {
        if (controller.disconnect_pending || controller.peer_state) {
            controller.reconnect_time = 0;
            controller.service_requested = 1;
        } else {
            /* Sample the radio request before the period check. A zero
             * limit alone cannot reject a wrapped timer at tick zero. */
            const volatile Controller *pad = &controller;
            uint8_t requested = pad->service_requested;
            uint16_t limit = requested ? RECONNECT_WINDOW : 0;
            if (!(elapsed % RECONNECT_PERIOD) && elapsed <= limit && requested &&
                !(controller.flags & SWITCH_PAGE) && controller.mode != MODE_FLASHPLAY)
                bluetooth_connect();
        }
    } else if (controller.pending_mode == IDLE_MODE) {
        uint16_t limit = controller.service_requested ? RECONNECT_WINDOW : 0;
        if (elapsed > limit)
            controller.reconnect_time = limit + 1;
    }
}

static void service_inputs(uint8_t *page_address)
{
    battery_tick();
    motion_push();
    indicator_tick();
    switch_retry(page_address);
    charge_tick();
    service_tick();
    gamepad_service();
    render_tick();
}

void user_task(void)
{
    /* The page address follows the eight-word receive buffer in the
     * user task's workspace. */
    struct {
        uint32_t message[USER_MESSAGE_WORDS];
        uint8_t page_address[sizeof controller.peer_address];
    } work;
    for (;;) {
        if (task_wait(work.message) != MESSAGE_RECEIVED)
            continue;
        if (work.message[0] == USER_START) {
            controller.stopping = 0;
            task_delay(1);
        } else if (work.message[0] == USER_TICK) {
            task_delay(1);
            if (controller.stopping) {
                task_post(user_name, USER_STOP, 0, NULL);
                continue;
            }
            if (controller.usb_suspended) {
                task_delay(2);
                if (++controller.suspend_ticks >= 101) {
                    controller.suspend_ticks = 0;
                    controller.usb_suspended = 0;
                }
            } else {
                service_inputs(work.page_address);
            }
        } else {
            continue;
        }
        task_post(user_name, USER_TICK, 0, NULL);
    }
}
