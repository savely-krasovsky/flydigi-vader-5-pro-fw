#include "user.h"
#include "bt/connect.h"
#include "power.h"
#include "gamepad.h"
#include "reconnect.h"
#include "task_state.h"
#include "base/state.h"
#include "btstack/host.h"
#include "btctrler/search.h"
#include "buttons.h"
#include "app_charge.h"
#include "input/motion.h"
#include "kernel/message.h"
#include "lighting/animation.h"
#include "power/battery.h"
#include "bluetooth_events.h"
#include "system/connection.h"
#include "state/connection_policy.h"
#include "state/flags.h"
#include "lighting/indicator.h"
#include "state/mode_state.h"
#include "state/report_timing.h"
#include "state/peers.h"
#include "system/os/os_api.h"
#include <stdbool.h>

MODULE_STATE struct {
    uint8_t indicator_time;
    uint8_t indicator_ticks;
    uint8_t charge_samples;
    uint8_t service_divider;
} user_work;

MODULE_STATE TaskState task_values;

const TaskState *task_state(void)
{
    return &task_values;
}

void task_set_indicator_period(uint8_t value)
{
    task_values.indicator_period = value;
}

void task_set_service_requested(uint8_t value)
{
    task_values.service_requested = value;
}

void task_set_service_time(uint16_t value)
{
    task_values.service_time = value;
}

void task_set_mode_delay(uint16_t value)
{
    task_values.mode_delay = value;
}

uint16_t task_count_mode_delay(void)
{
    return ++task_values.mode_delay;
}

void shutdown_signal(void)
{
    task_values.stopping = 1;
    os_time_dly(1);
    board_trigger_low();
}

enum { CHARGE_SAMPLES = 10 };
/* A bit of link_flags(). */
enum { INDICATOR_DISABLED = 1u << 25 };
enum { CHARGE_BLINK_TICKS = 51, BLINK_TICKS = 26, BATTERY_LOW = 1 };
/* The retries of a Switch connection. */
enum { PAGE_TIME_MS = 1000, PAGE_TICKS = 150, CONNECT_TICKS = 400, RETRY_DELAY = 40 };
enum { SERVICE_DIVIDER = 10, RECONNECT_PERIOD = 100 };
enum { USER_MESSAGE_WORDS = 8, UPDATE_PAUSE_LIMIT = 101, PAGE_WORKSPACE_BYTES = 8 };

/* True once in a number of ticks. */
static bool indicator_due(unsigned ticks)
{
    if (user_work.indicator_ticks < ticks)
        return false;
    user_work.indicator_ticks = 0;
    return true;
}

static void indicate_idle(void)
{
    /* Snapshot both charge bytes before the blink test.
     * The debounce step takes a fresh connection sample. */
    uint8_t active = charger_active();
    uint8_t level = battery_state()->charge_level;
    if (active && level != CHARGE_LEVEL_FULL && indicator_due(CHARGE_BLINK_TICKS))
        indicator_set_reverse(!indicator_state()->reverse);
}

static void indicate_battery(void)
{
    if (battery_state()->level > BATTERY_LOW) {
        indicator_refresh();
        return;
    }
    if (!indicator_due(BLINK_TICKS))
        return;
    if (indicator_state()->reverse) {
        indicator_set_reverse(0);
        indicator_refresh();
    } else {
        indicator_set_reverse(1);
    }
}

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
    if (pending == WAKE_MODE || paused)
        return;

    if (!link_flags_test(PEER_LINKED)) {
        if (pending == IDLE_MODE && !link_flags_test(PEER_LINKED)) {
            indicate_idle();
            return;
        }
        if (!indicator_due(task_values.indicator_period + 1u))
            return;
        if (mode_state()->mode == MODE_SWITCH) {
            indicator_advance();
            return;
        }
    } else if (charger_active()) {
        if (battery_state()->charge_level == CHARGE_LEVEL_FULL) {
            indicator_refresh();
            return;
        }
        if (!indicator_due(CHARGE_BLINK_TICKS))
            return;
    } else if (indicator_state()->profile_mask >= LIGHT_FLASHING) {
        if (!indicator_due(BLINK_TICKS))
            return;
    } else {
        indicate_battery();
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
    if (connection_policy()->retry_phase == RETRY_PAGE) {
        if (policy_count_retry()) {
            bluetooth_connect();
            policy_set_retry_phase(RETRY_CONNECT);
            policy_set_retry_ticks(0);
        }
    } else if (connection_policy()->retry_phase == RETRY_CONNECT) {
        if (policy_count_retry()) {
            bluetooth_disconnect();
            link_flags_set(RETRY_DISCONNECT);
            policy_set_retry_phase(0);
            policy_set_retry_action(RETRY_PAGE);
            policy_set_retry_delay(RETRY_DELAY);
            return RETRY_DELAY;
        }
    } else if (connection_policy()->retry_phase == RETRY_WAIT) {
        if (connection_policy()->retry_ticks) {
            bool expired = policy_count_retry();
            /* The radio can update the shared delay after each
             * disconnect sample, even before the count expires. */
            bool ready = !(connection_state()->disconnect_pending & 1);
            if (ready && expired) {
                bluetooth_disconnect();
                link_flags_set(RETRY_DISCONNECT);
                policy_set_retry_action(RETRY_CONNECT);
                policy_set_retry_delay(RETRY_DELAY);
                policy_set_retry_phase(0);
                return RETRY_DELAY;
            }
        }
    }
    return connection_policy()->retry_delay;
}

static void switch_retry(uint8_t *peer)
{
    if (mode_state()->mode != MODE_SWITCH || mode_state()->request == INCOMING_CONNECTION)
        return;

    uint8_t delay = retry_timeout();
    if (!delay)
        return;
    policy_set_retry_delay(--delay);
    if (delay)
        return;
    if (connection_policy()->retry_action == RETRY_PAGE) {
        mode_state_set_flags(mode_state()->flags | CONNECT_REQUEST);
        read_page_address(peer);
        radio_random_page(peer, PAGE_TIME_MS);
        policy_set_retry_phase(RETRY_PAGE);
        policy_set_retry_ticks(PAGE_TICKS);
    } else {
        bluetooth_connect();
        policy_set_retry_phase(RETRY_CONNECT);
        policy_set_retry_ticks(CONNECT_TICKS);
    }
}

static void charge_tick(void)
{
    if (!charger_active()) {
        battery_set_charge_level(CHARGE_LEVEL_NONE);
    } else if (buttons_power_active(POWER_FIRST)) {
        if (user_work.charge_samples)
            --user_work.charge_samples;
        else
            battery_set_charge_level(CHARGE_LEVEL_CHARGING);
    } else if (++user_work.charge_samples >= CHARGE_SAMPLES) {
        user_work.charge_samples = CHARGE_SAMPLES;
        battery_set_charge_level(CHARGE_LEVEL_FULL);
    }
}

static void service_tick(void)
{
    if (++user_work.service_divider < SERVICE_DIVIDER)
        return;
    user_work.service_divider = 0;
    ++task_values.service_time;
    uint16_t elapsed = connection_policy()->reconnect_time + 1;
    policy_set_reconnect_time(elapsed);
    if (mode_state()->pending == RECONNECT_MODE) {
        /* The radio can change peer state during a disconnect.
         * Sample both bytes before restarting the window. */
        uint8_t disconnect = connection_state()->disconnect_pending;
        uint8_t peer = connection_state()->peer;
        if (disconnect || peer) {
            policy_set_reconnect_time(0);
            task_values.service_requested = 1;
        } else {
            /* Keep the radio request sampled before the period check. */
            uint8_t requested = task_values.service_requested;
            uint16_t limit = reconnect_window(requested);
            if (!(elapsed % RECONNECT_PERIOD) && elapsed <= limit)
                reconnect_if_requested(requested);
        }
    } else if (mode_state()->pending == IDLE_MODE) {
        uint16_t limit = reconnect_window(task_values.service_requested);
        if (elapsed > limit)
            policy_set_reconnect_time(limit + 1);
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

void user_task(void *arg)
{
    (void)arg;
    /* The eight-byte workspace follows the inbox on the task stack.
     * Only the first six bytes hold the address passed to the radio. */
    uint8_t page_address[PAGE_WORKSPACE_BYTES];
    uint32_t message[USER_MESSAGE_WORDS];

    for (;;) {
        if (task_wait(message) != MESSAGE_RECEIVED)
            continue;
        if (message[0] == USER_START) {
            task_values.stopping = 0;
            os_time_dly(1);
        } else if (message[0] == USER_TICK) {
            os_time_dly(1);
            /* Both requests can arrive during the delay. Any nonzero
             * stop request takes priority over an update pause. */
            if (task_values.stopping) {
                os_taskq_post_type(user_name, USER_STOP, 0, NULL);
                continue;
            }
            if (report_timing()->paused) {
                /* Count one iteration after both delays. An incoming serial
                 * request can restart the counter during either delay. */
                os_time_dly(2);
                report_set_pause_count(report_timing()->pause_count + 1);
                if (report_timing()->pause_count >= UPDATE_PAUSE_LIMIT) {
                    report_set_pause_count(0);
                    report_set_paused(0);
                }
            } else {
                service_inputs(page_address);
            }
        } else {
            continue;
        }
        os_taskq_post_type(user_name, USER_TICK, 0, NULL);
    }
}
