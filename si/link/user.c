#include "link/user.h"
#include "link/peer.h"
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
#include <stdbool.h>

enum {
    USER_START = 0x400001,
    USER_TICK = 0x400003,
    USER_STOP = 0x400007,
    CHARGE_PIN = 1u << 8,
    CHARGE_FULL_LEVEL = 2,
    INDICATOR_DISABLED = 1u << 25,
    USER_MESSAGE_WORDS = 8,
    PAGE_WORKSPACE_BYTES = 8,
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

static void advance_switch_indicator(void)
{
    /* Both ends publish the shifted mask before correcting it and
     * changing direction. */
    volatile Controller *pad = &controller;
    if (pad->indicator_reverse) {
        uint8_t next = pad->indicator_mask >> 1;
        pad->indicator_mask = next;
        if (!next) {
            pad->indicator_mask = 2;
            pad->indicator_reverse = 0;
        }
    } else {
        uint8_t next = pad->indicator_mask << 1;
        pad->indicator_mask = next;
        if (next == 16) {
            pad->indicator_mask = 4;
            pad->indicator_reverse = 1;
        }
    }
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
    /* The pending mode and the indicator byte are sampled together,
     * including during a wake transition. */
    uint32_t pending = controller.pending_mode;
    uint8_t mode = pad->indicator_mode;
    if (pending == WAKE_MODE || (mode & 1))
        return;

    if (!(pad->flags & PEER_LINKED)) {
        if (pending == IDLE_MODE && !(pad->flags & PEER_LINKED)) {
            /* Snapshot both charge bytes before the blink test.
             * The debounce step takes a fresh connection sample. */
            uint8_t active = pad->charge_active;
            uint8_t level = pad->charge_level;
            if (!active)
                return;
            if (level != CHARGE_FULL_LEVEL && controller.indicator_ticks >= 51) {
                controller.indicator_ticks = 0;
                controller.indicator_reverse = !controller.indicator_reverse;
            }
            return;
        }
        if (controller.indicator_ticks <= controller.indicator_period)
            return;
        controller.indicator_ticks = 0;
        if (controller.mode == MODE_SWITCH) {
            advance_switch_indicator();
            return;
        }
    } else if (controller.charge_active) {
        if (controller.charge_level == CHARGE_FULL_LEVEL) {
            indicator_refresh();
            return;
        }
        if (controller.indicator_ticks < 51)
            return;
        controller.indicator_ticks = 0;
    } else if (controller.profile_mask >= 16) {
        if (controller.indicator_ticks < 26)
            return;
        controller.indicator_ticks = 0;
    } else {
        if (controller.battery_level > 1)
            indicator_refresh();
        else if (controller.indicator_ticks >= 26) {
            controller.indicator_ticks = 0;
            if (controller.indicator_reverse) {
                controller.indicator_reverse = 0;
                indicator_refresh();
            } else {
                controller.indicator_reverse = 1;
            }
        }
        return;
    }

    /* Searching, charging and unassigned profiles refresh on the
     * opposite edge to the low-battery warning. */
    if (controller.indicator_reverse) {
        controller.indicator_reverse = 0;
    } else {
        controller.indicator_reverse = 1;
        indicator_refresh();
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
    if (controller.retry_phase == RETRY_PAGE) {
        if (controller.retry_ticks && !--controller.retry_ticks) {
            bluetooth_connect();
            controller.retry_phase = RETRY_CONNECT;
            controller.retry_ticks = 0;
        }
    } else if (controller.retry_phase == RETRY_CONNECT) {
        if (controller.retry_ticks && !--controller.retry_ticks) {
            bluetooth_disconnect();
            controller.flags |= RETRY_DISCONNECT;
            controller.retry_phase = 0;
            controller.retry_action = RETRY_PAGE;
            *delay = RETRY_DELAY;
            return RETRY_DELAY;
        }
    } else if (controller.retry_phase == RETRY_WAIT) {
        if (controller.retry_ticks) {
            uint16_t remaining = --controller.retry_ticks;
            /* The radio can update the shared delay after each
             * disconnect sample, even before the count expires. */
            const volatile Controller *pad = &controller;
            bool ready = !(pad->disconnect_pending & 1);
            if (!remaining && ready) {
                bluetooth_disconnect();
                controller.flags |= RETRY_DISCONNECT;
                controller.retry_action = RETRY_CONNECT;
                *delay = RETRY_DELAY;
                controller.retry_phase = 0;
                return RETRY_DELAY;
            }
        }
    }
    return *delay;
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
        const volatile Controller *pad = &controller;
        /* The radio can change peer state during a disconnect.
         * Sample both bytes before restarting the window. */
        uint8_t disconnect = pad->disconnect_pending;
        uint8_t peer = pad->peer_state;
        if (disconnect || peer) {
            controller.reconnect_time = 0;
            controller.service_requested = 1;
        } else {
            /* Sample the radio request before the period check. A zero
             * limit alone cannot reject a wrapped timer at tick zero. */
            uint8_t requested = pad->service_requested;
            uint16_t limit = 0;
            if (requested)
                limit = RECONNECT_WINDOW;
            if (!(elapsed % RECONNECT_PERIOD) && elapsed <= limit && requested) {
                uint32_t flags = pad->flags;
                uint8_t mode = pad->mode;
                if (!(flags & SWITCH_PAGE) && mode != MODE_FLASHPLAY)
                    bluetooth_connect();
            }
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
    /* The eight-byte workspace follows the inbox on the task stack.
     * Only the first six bytes hold the address passed to the radio. */
    uint8_t page_address[PAGE_WORKSPACE_BYTES];
    uint32_t message[USER_MESSAGE_WORDS];

    for (;;) {
        if (task_wait(message) != MESSAGE_RECEIVED)
            continue;
        if (message[0] == USER_START) {
            controller.stopping = 0;
            task_delay(1);
        } else if (message[0] == USER_TICK) {
            task_delay(1);
            /* Both requests can arrive during the delay. Any nonzero
             * stop request takes priority over USB suspension. */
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
                service_inputs(page_address);
            }
        } else {
            continue;
        }
        task_post(user_name, USER_TICK, 0, NULL);
    }
}
