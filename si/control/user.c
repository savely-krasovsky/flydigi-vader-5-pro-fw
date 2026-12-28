#include "control/user.h"
#include "base/state.h"
#include "bluetooth/hci.h"
#include "bluetooth/search.h"
#include "control/gamepad.h"
#include "control/reconnect.h"
#include "control/task_state.h"
#include "driver/br23.h"
#include "driver/charger_detect.h"
#include "input/motion.h"
#include "kernel/message.h"
#include "kernel/task_config.h"
#include "lighting/render.h"
#include "system/battery.h"
#include "system/bluetooth_events.h"
#include "system/connection.h"
#include "system/flags.h"
#include "system/indicator.h"
#include "system/mode_state.h"
#include "system/pacing.h"
#include "system/peers.h"
#include <stdbool.h>

MODULE_STATE struct {
    uint8_t indicator_time;
    uint8_t indicator_ticks;
    uint8_t charge_samples;
    uint8_t service_divider;
} user_work;

TaskState task_state;

enum {
    USER_START = 0x400001,
    USER_TICK = 0x400003,
    USER_STOP = 0x400007,
    CHARGE_PIN = 1u << 8,
    CHARGE_FULL_LEVEL = 2,
    INDICATOR_DISABLED = 1u << 25,
    USER_MESSAGE_WORDS = 8,
    UPDATE_PAUSE_LIMIT = 101,
    PAGE_WORKSPACE_BYTES = 8,
    RETRY_DELAY = 40,
    RECONNECT_PERIOD = 100,
};

static void indicator_tick(void)
{
    /* The radio can change link state between the disable, connection
     * and idle checks. Each check samples the shared flags. */
    ++user_work.indicator_ticks;
    if (link_flags_test(INDICATOR_DISABLED))
        return;
    ++user_work.indicator_time;
    /* The pending mode and the indicator byte are sampled together,
     * including during a wake transition. */
    uint32_t pending = mode_state()->pending;
    bool paused = indicator_paused();
    if (pending == WAKE_MODE)
        return;
    bool idle = pending == IDLE_MODE;
    if (paused)
        return;

    if (!link_flags_test(PEER_LINKED)) {
        if (idle && !link_flags_test(PEER_LINKED)) {
            /* Snapshot both charge bytes before the blink test.
             * The debounce step takes a fresh connection sample. */
            uint8_t active = charger_active();
            uint8_t level = battery_state()->charge_level;
            if (!active)
                return;
            if (level != CHARGE_FULL_LEVEL && user_work.indicator_ticks >= 51) {
                user_work.indicator_ticks = 0;
                indicator_set_reverse(!indicator_state()->reverse);
            }
            return;
        }
        if (user_work.indicator_ticks <= task_state.indicator_period)
            return;
        user_work.indicator_ticks = 0;
        if (mode_state()->mode == MODE_SWITCH) {
            indicator_advance();
            return;
        }
    } else if (charger_active()) {
        if (battery_state()->charge_level == CHARGE_FULL_LEVEL) {
            indicator_refresh();
            return;
        }
        if (user_work.indicator_ticks < 51)
            return;
        user_work.indicator_ticks = 0;
    } else if (indicator_state()->profile_mask >= 16) {
        if (user_work.indicator_ticks < 26)
            return;
        user_work.indicator_ticks = 0;
    } else {
        if (battery_state()->level <= 1) {
            if (user_work.indicator_ticks < 26)
                return;
            user_work.indicator_ticks = 0;
            if (indicator_state()->reverse) {
                indicator_set_reverse(0);
                indicator_refresh();
            } else {
                indicator_set_reverse(1);
            }
        } else {
            indicator_refresh();
        }
        return;
    }

    /* Searching, charging and unassigned profiles refresh on the
     * opposite edge to the low-battery warning. */
    if (indicator_state()->reverse) {
        indicator_set_reverse(0);
    } else {
        indicator_set_reverse(1);
        indicator_refresh();
    }
}

/* The newly armed duration is visible before its first tick. Count that
 * tick against the local duration even if a notification updates the
 * shared delay in the meantime. */
static uint8_t retry_timeout(void)
{
    /* A radio callback can update the retry state. Choose the action before
     * calling out and restart the timer for the selected phase afterwards. */
    if (connection_state()->retry_phase == RETRY_PAGE) {
        if (connection_count_retry()) {
            bluetooth_connect();
            connection_set_retry_phase(RETRY_CONNECT);
            connection_set_retry_ticks(0);
        }
    } else if (connection_state()->retry_phase == RETRY_CONNECT) {
        if (connection_count_retry()) {
            bluetooth_disconnect();
            link_flags_set(RETRY_DISCONNECT);
            connection_set_retry_phase(0);
            connection_set_retry_action(RETRY_PAGE);
            connection_set_retry_delay(RETRY_DELAY);
            return RETRY_DELAY;
        }
    } else if (connection_state()->retry_phase == RETRY_WAIT) {
        if (connection_state()->retry_ticks) {
            bool expired = connection_count_retry();
            /* The radio can update the shared delay after each
             * disconnect sample, even before the count expires. */
            bool ready = !(connection_state()->disconnect_pending & 1);
            if (ready && expired) {
                bluetooth_disconnect();
                link_flags_set(RETRY_DISCONNECT);
                connection_set_retry_action(RETRY_CONNECT);
                connection_set_retry_delay(RETRY_DELAY);
                connection_set_retry_phase(0);
                return RETRY_DELAY;
            }
        }
    }
    return connection_state()->retry_delay;
}

static void switch_retry(uint8_t *peer)
{
    if (mode_state()->mode != MODE_SWITCH || mode_state()->request == INCOMING_CONNECTION)
        return;

    uint8_t delay = retry_timeout();
    if (!delay)
        return;
    connection_set_retry_delay(--delay);
    if (delay)
        return;
    if (connection_state()->retry_action == RETRY_PAGE) {
        mode_state_set_flags(mode_state()->flags | CONNECT_REQUEST);
        read_page_address(peer);
        radio_random_page(peer, 1000);
        connection_set_retry_phase(RETRY_PAGE);
        connection_set_retry_ticks(150);
    } else {
        bluetooth_connect();
        connection_set_retry_phase(RETRY_CONNECT);
        connection_set_retry_ticks(400);
    }
}

static void charge_tick(void)
{
    if (!charger_active()) {
        battery_set_charge_level(0);
    } else if (!(GPIO_A->input & CHARGE_PIN)) {
        if (user_work.charge_samples)
            --user_work.charge_samples;
        else
            battery_set_charge_level(1);
    } else if (++user_work.charge_samples >= 10) {
        user_work.charge_samples = 10;
        battery_set_charge_level(CHARGE_FULL_LEVEL);
    }
}

static void service_tick(void)
{
    if (++user_work.service_divider < 10)
        return;
    user_work.service_divider = 0;
    ++task_state.service_time;
    uint16_t elapsed = connection_state()->reconnect_time + 1;
    connection_set_reconnect_time(elapsed);
    if (mode_state()->pending == RECONNECT_MODE) {
        /* The radio can change peer state during a disconnect.
         * Sample both bytes before restarting the window. */
        uint8_t disconnect = connection_state()->disconnect_pending;
        uint8_t peer = connection_state()->peer;
        if (disconnect || peer) {
            connection_set_reconnect_time(0);
            task_state.service_requested = 1;
        } else {
            /* Keep the radio request sampled before the period check. */
            uint8_t requested = task_state.service_requested;
            uint16_t limit = reconnect_window(requested);
            if (!(elapsed % RECONNECT_PERIOD) && elapsed <= limit)
                reconnect_if_requested(requested);
        }
    } else if (mode_state()->pending == IDLE_MODE) {
        uint16_t limit = reconnect_window(task_state.service_requested);
        if (elapsed > limit)
            connection_set_reconnect_time(limit + 1);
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
            task_state.stopping = 0;
            task_delay(1);
        } else if (message[0] == USER_TICK) {
            task_delay(1);
            /* Both requests can arrive during the delay. Any nonzero
             * stop request takes priority over an update pause. */
            if (task_state.stopping) {
                task_post(user_name, USER_STOP, 0, NULL);
                continue;
            }
            if (pacing_state()->paused) {
                /* Count one iteration after both delays. An incoming serial
                 * request can restart the counter during either delay. */
                task_delay(2);
                pacing_set_pause_count(pacing_state()->pause_count + 1);
                if (pacing_state()->pause_count >= UPDATE_PAUSE_LIMIT) {
                    pacing_set_pause_count(0);
                    pacing_set_paused(0);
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
