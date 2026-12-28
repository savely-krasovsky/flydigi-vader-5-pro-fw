#include "control/bluetooth.h"
#include "kernel/heap.h"
#include "base/state.h"
#include "bluetooth/commands.h"
#include "bluetooth/hid_input.h"
#include "bluetooth/host_init.h"
#include "bluetooth/search.h"
#include "control/board_power.h"
#include "control/task_state.h"
#include "driver/br23.h"
#include "driver/buttons.h"
#include "driver/charger_detect.h"
#include "driver/shutdown.h"
#include "feedback/rumble.h"
#include "input/gamepad.h"
#include "input/reports.h"
#include "kernel/message.h"
#include "kernel/task_config.h"
#include "link/board.h"
#include "link/mode.h"
#include "switch/report.h"
#include "switch/session.h"
#include "system/bluetooth_events.h"
#include "system/cable.h"
#include "system/connection.h"
#include "system/flags.h"
#include "system/indicator.h"
#include "system/mode_state.h"
#include "system/pacing.h"
#include "system/peers.h"
#include "system/settings.h"
#include "usb/endpoint.h"
#include <stdbool.h>

MODULE_STATE struct {
    uint8_t restored_action;
    uint8_t switch_divider;
} bluetooth_work;

enum {
    ALTERNATE_WAKE = 1u << 22,
    WAKE_CHANGED = 1u << 24,
    CABLE_PRESENT = 1u << 28,
    LE_PAIR_REQUEST = 1,
    LE_CONNECT_REQUEST = 3,
    RESUME_LINK = 2, /* Restore the link without setting CONNECT_REQUEST. */
    PAIRING_REQUESTED = 2,
    PAIR_INTERVAL = 8,
    CONNECT_INTERVAL = 25,
    PAIR_TICKS = 250
};

/* The USB, Bluetooth and report workers update these fields independently. */

static void post(BluetoothEvent event)
{
    task_post(bt_main_name, event, 0, NULL);
}

static void set_request(bool pair)
{
    mode_state_set_request(pair ? INCOMING_CONNECTION : OUTGOING_CONNECTION);
    task_state.indicator_period = pair ? PAIR_INTERVAL : CONNECT_INTERVAL;
    task_state.service_requested = 1;
}

static inline void restore_connection(bool request)
{
    switch (mode_state()->mode) {
        case MODE_FIXED_CLOCK:
            indicator_set_profile_mask(1);
            break;
        case MODE_BLUETOOTH:
            indicator_set_profile_mask(3);
            break;
        case MODE_SWITCH:
            indicator_set_profile_mask(15);
            break;
        case MODE_FLASHPLAY:
            indicator_set_profile_mask(15);
            flashplay_profile()->connect = LE_CONNECT_REQUEST;
            break;
    }
    task_state.mode_delay = 0;
    if (request)
        mode_state_set_flags(mode_state()->flags | CONNECT_REQUEST);
    set_request(false);
    mode_state_set_pending(PENDING_CONNECT);
    post(BT_CONNECT);
}

static void restore_pairing(void)
{
    switch (mode_state()->mode) {
        case MODE_FIXED_CLOCK:
            if (peers_state()->alternate) {
                peers_set_option(10);
                indicator_set_profile_mask(2);
            } else {
                indicator_set_profile_mask(1);
            }
            break;
        case MODE_BLUETOOTH:
            indicator_set_profile_mask(3);
            break;
        case MODE_SWITCH:
            indicator_set_profile_mask(15);
            break;
        case MODE_FLASHPLAY:
            /* A restored Flashplay pairing reasserts the active transport. */
            mode_state_set_mode(MODE_FLASHPLAY);
            indicator_set_profile_mask(15);
            flashplay_profile()->pair = 1;
            flashplay_profile()->connect = LE_PAIR_REQUEST;
            mode_state_set_request(INCOMING_CONNECTION);
            task_state.indicator_period = PAIR_INTERVAL;
            goto post_pair;
    }
    connection_set_wireless_selected(1);
    mode_state_set_request(INCOMING_CONNECTION);
    task_state.indicator_period = PAIR_INTERVAL;
post_pair:
    task_state.service_requested = 1;
    mode_state_set_pending(PENDING_PAIR);
    post(BT_PAIR);
}

static inline bool pairing_held(void)
{
    if (++task_state.mode_delay == 1)
        task_delay(3);
    return task_state.mode_delay >= PAIR_TICKS;
}

static void select_startup(void)
{
    if (gamepad_state()->buttons & (1u << PAD_HOME)) {
        if (pairing_held())
            connection_set_wireless_selected(1);
        if (connection_state()->wireless_selected == 1) {
            mode_state_set_request(INCOMING_CONNECTION);
            task_state.indicator_period = PAIR_INTERVAL;
            task_state.service_requested = 1;
            mode_state_set_pending(PENDING_PAIR);
            post(BT_PAIR);
        }
    } else if (task_state.mode_delay >= 3) {
        task_state.mode_delay = 0;
        mode_state_set_flags(mode_state()->flags | CONNECT_REQUEST);
        set_request(false);
        mode_state_set_pending(PENDING_CONNECT);
        if (mode_state()->mode == MODE_FLASHPLAY)
            flashplay_profile()->connect = LE_CONNECT_REQUEST;
        else
            flashplay_profile()->connect = 0;
        post(BT_CONNECT);
    } else if (charger_input_present() && !mode_state()->pending) {
        mode_state_set_mode(MODE_SWITCH);
        mode_state_set_pending(IDLE_MODE);
        post(BT_CABLE);
    }
}

static void start(void)
{
    bluetooth_work.restored_action = 0;
    const ModeRecord *saved = settings_load_mode();
    if (saved) {
        mode_state_set_mode(saved->mode);
        bluetooth_work.restored_action = saved->action;
        settings_clear_mode();
        switch (bluetooth_work.restored_action) {
            case PENDING_PAIR:
                restore_pairing();
                break;
            case PENDING_CONNECT:
                restore_connection(true);
                break;
            case RESUME_LINK:
                restore_connection(false);
                break;
        }
    } else {
        select_startup();
    }
    task_delay(1);
    if (!mode_state()->pending)
        post(BT_START);
}

static void queue_power_off(void)
{
    mode_state_set_pending(WAKE_MODE);
    post(BT_POWER_OFF);
}

static inline void save_and_reset(PendingMode action)
{
    records_save_mode(action);
    task_delay(1);
    mode_reset();
}

static inline void leave_usb(void)
{
    cable_set_linked(0);
    board_disconnect_usb();
    link_flags_clear(USB_HOST);
    link_flags_clear(PEER_LINKED);
    indicator_set_mode(1);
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
            task_delay(2);
            queue_power_off();
            return;
        }
        if (link_flags_test(RESUME_CLASSIC) || !mode_state()->hold) {
            link_flags_clear(RESUME_CLASSIC);
            mode_state_set_pending(PENDING_CONNECT);
            records_save_mode(PENDING_CONNECT);
            task_delay(1);
            mode_reset();
            return;
        }
        if (cable_state()->phase < 3) {
            task_delay(1);
            mode_reset();
            return;
        }
        leave_usb();
        /* The Switch path samples the vendor session twice after detach. */
        if (link_flags_test(VENDOR_SESSION) && link_flags_test(VENDOR_SESSION)) {
            task_delay(10);
            mode_reset();
        }
    } else {
        leave_usb();
    }
    mode_state_set_pending(PENDING_CONNECT);
    post(BT_CONNECT);
}

static void cable_button(void)
{
    if (mode_state()->mode != MODE_FIXED_CLOCK && mode_state()->mode != MODE_SWITCH &&
        mode_state()->mode != MODE_BLUETOOTH && mode_state()->mode != MODE_FLASHPLAY)
        return;
    mode_state_set_flags(gamepad_state()->buttons);
    if (gamepad_state()->buttons & (1u << PAD_HOME)) {
        if (pairing_held())
            connection_set_wireless_selected(1);
        if (connection_state()->wireless_selected == 1) {
            set_request(true);
            save_and_reset(PENDING_PAIR);
        }
    } else if (task_state.mode_delay >= 2) {
        task_state.mode_delay = 0;
        mode_state_set_flags(mode_state()->flags | CONNECT_REQUEST);
        set_request(false);
        save_and_reset(PENDING_CONNECT);
    } else if (charger_input_present()) {
        if (!(GPIO_A->input & (1u << 15)))
            (void)GPIO_A->input;
        if (!mode_state()->pending) {
            mode_state_set_mode(MODE_SWITCH);
            mode_state_set_pending(IDLE_MODE);
            post(BT_CABLE);
        }
    }
}

static void cable_tick(void)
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
        connection_set_wired_requested(0);
        indicator_set_mode(0);
        if (mode_state()->mode == MODE_SWITCH && cable_state()->phase >= 3 &&
            report_flags_test(SWITCH_DETACH) && (gamepad_state()->buttons & (1u << PAD_HOME))) {
            cable_set_linked(0);
            board_disconnect_usb();
            report_flags_clear(SWITCH_DETACH);
            link_flags_clear(USB_HOST);
            link_flags_clear(PEER_LINKED);
            link_flags_set(CABLE_PRESENT);
            mode_state_set_pending(PENDING_CONNECT);
            post(BT_CONNECT);
        }
    }
    if (mode_state()->pending == IDLE_MODE)
        post(BT_CABLE);
}

static void schedule_classic(void)
{
    task_state.service_requested = 1;
    mode_state_set_pending(RECONNECT_MODE);
    pacing_set_interval(1);
    post(BT_CLASSIC);
}

static uint8_t select_peer(void)
{
    uint8_t mode = mode_state()->mode;
    board_set_pairing(PAIRING_INITIAL);
    if (mode == MODE_BLUETOOTH) {
        peers_select(&peers_state()->classic[PEER_BLUETOOTH]);
    } else if (mode == MODE_SWITCH) {
        peers_select(&peers_state()->classic[PEER_SWITCH]);
    } else if (mode == MODE_FIXED_CLOCK) {
        if (peers_state()->alternate) {
            peers_select(&peers_state()->classic[PEER_ALTERNATE]);
        } else {
            peers_set_option(0);
            peers_select(&peers_state()->classic[PEER_PRIMARY]);
        }
    } else {
        return mode;
    }
    /* The selected transport may change while ROM copies the peer. */
    return mode_state()->mode;
}

typedef struct {
    bool enabled, incoming;
    uint16_t delay;
    uint8_t request;
} ConnectionPolicy;

static inline ConnectionPolicy reconnect_policy(uint8_t mode)
{
    ConnectionPolicy result;
    switch (mode) {
        case MODE_SWITCH:
        case MODE_BLUETOOTH:
            result.enabled = true;
            result.incoming = false;
            result.delay = 0;
            result.request = OUTGOING_CONNECTION;
            break;
        case MODE_FIXED_CLOCK: {
            unsigned peer = peers_state()->alternate;
            result.request = peer ? OUTGOING_CONNECTION : INCOMING_CONNECTION;
            result.incoming = !peer;
            result.delay = peer ? 0 : 200;
            result.enabled = peer != 0;
            break;
        }
        default:
            result.enabled = false;
            result.incoming = true;
            result.delay = 200;
            result.request = INCOMING_CONNECTION;
            break;
    }
    return result;
}

static void clear_peer(void)
{
    connection_set_peer(0);
    connection_set_control_ready(0);
}

static void restart_flashplay(void)
{
    host_restart();
    post(BT_FLASHPLAY);
}

static void prepare_classic(bool incoming)
{
    connection_set_incoming(incoming);
    pacing_set_interval(1);
    connection_set_wireless_ready(0);
    connection_set_hid_ready(0);
    connection_set_disconnect_pending(0);
}

static inline void start_classic(bool pair)
{
    link_flags_clear(PEER_LINKED);
    host_start();
    if (pair)
        connection_set_wireless_selected(1);
    connection_set_link_pending(1);
    connection_set_reconnect_time(0);
    if (pair)
        mode_state_set_request(INCOMING_CONNECTION);
    task_state.indicator_period = pair ? PAIR_INTERVAL : CONNECT_INTERVAL;
    schedule_classic();
}

/* Pairing samples the transport after closing the previous control
 * channel. Reconnection has already selected a peer at that point. */
static void pair_link(void)
{
    clear_peer();
    uint8_t mode = mode_state()->mode;
    board_set_pairing(PAIRING_REQUESTED);
    if (mode == MODE_FLASHPLAY) {
        restart_flashplay();
        return;
    }
    flashplay_profile()->connect = 0;
    prepare_classic(true);
    start_classic(true);
}

static void reconnect(void)
{
    uint8_t mode = select_peer();
    clear_peer();
    if (mode == MODE_FLASHPLAY) {
        restart_flashplay();
        return;
    }
    prepare_classic(false);
    flashplay_profile()->connect = 0;
    ConnectionPolicy policy = reconnect_policy(mode);
    connection_set_connect_enabled(policy.enabled);
    connection_set_connect_delay(policy.delay);
    connection_set_wireless_selected(policy.incoming);
    connection_set_incoming(policy.incoming);
    mode_state_set_request(policy.request);
    start_classic(false);
}

static void flashplay_tick(void)
{
    task_delay(1);
    profiles_save();
    if (connection_state()->peer) {
        link_flags_set(PEER_LINKED);
    } else {
        link_flags_clear(PEER_LINKED);
        if (peers_count_delay())
            connection_set_peer(1);
    }
    if (connection_state()->wired_requested) {
        if (charger_input_present()) {
            mode_reset();
        } else {
            if (connection_state()->peer) {
                connection_set_peer(0);
                connection_set_control_ready(0);
                /* PI32v2 passes an aggregate through a pointer to its outgoing
                 * copy. The HCI handle field therefore carries the low half
                 * of a stack address, including for a valid LE handle. */
                hci_command(&hci_commands[DISCONNECT], connection_state()->le_handle, 0x13);
            }
            mode_state_set_pending(WAKE_MODE);
            connection_set_wake_delay(0xff00);
            post(BT_POWER_OFF);
        }
    }
    if (mode_state()->pending == RECONNECT_MODE)
        post(BT_FLASHPLAY);
}

static inline void disconnect(void)
{
    if (connection_state()->disconnect_pending) {
        connection_set_disconnect_pending(0);
        connection_set_hid_ready(0);
        connection_set_wireless_ready(0);
        bluetooth_disconnect();
    }
}

static void power_off_tick(void)
{
    link_flags_clear(PEER_LINKED);
    mode_state_set_pending(WAKE_MODE);
    profiles_save();
    disconnect();
    connection_set_wake_delay(connection_state()->wake_delay + 1);
    task_delay(1);
    if (board_home_released()) {
        if (link_flags_test(WAKE_CHANGED)) {
            link_flags_clear(WAKE_CHANGED);
            mode_reset();
        }
        if (link_flags_test(CABLE_PRESENT))
            mode_reset();
        if (connection_state()->wake_delay < 81)
            goto retry;
    } else if (connection_state()->wake_delay < 1000) {
        goto retry;
    }
    shutdown_signal();
    task_delay(1);
    shutdown_power_off();

retry:
    queue_power_off();
}

static void delayed_connect(void)
{
    if (connection_state()->wireless_ready) {
        connection_set_connect_delay(0);
        return;
    }
    if (!connection_count_connect())
        return;
    connection_set_wireless_selected(0);
    connection_set_incoming(0);
    hci_command(&hci_commands[WRITE_SCAN_ENABLE], 0);
    mode_state_set_request(OUTGOING_CONNECTION);
    if (!(mode_state()->flags & CONNECT_REQUEST)) {
        link_flags_clear(SWITCH_PAGE);
    } else if (mode_state()->mode == MODE_SWITCH) {
        link_flags_set(SWITCH_PAGE);
        link_flags_set(PEER_CONNECTING);
        uint8_t peer[6];
        read_page_address(peer);
        radio_random_page(peer, 1400);
        connection_set_retry_ticks(200);
        connection_set_retry_phase(RETRY_PAGE);
        return;
    } else {
        mode_state_set_flags(mode_state()->flags & ~CONNECT_REQUEST);
    }
    bluetooth_connect();
}

static void wait_interval(int ticks)
{
    task_delay(ticks);
    int32_t left = pacing_state()->timeout;
    /* Form the difference before selecting the saturated result. */
    int32_t rest = (int32_t)((uint32_t)left - (uint32_t)ticks);
    pacing_set_timeout(left >= ticks ? rest : 0);
}

static void report_delay(void)
{
    unsigned interval = pacing_state()->interval;
    if (interval >= 4) {
        wait_interval(5);
    } else if (interval == 3) {
        wait_interval(4);
    } else if (interval >= 2) {
        wait_interval(3);
    } else {
        task_delay(1);
        int32_t timeout = pacing_state()->timeout;
        pacing_set_timeout(timeout ? (int32_t)((uint32_t)timeout - 1) : 0);
        if (mode_state()->mode == MODE_SWITCH && !(++bluetooth_work.switch_divider & 1))
            task_delay(1);
    }
    if (connection_state()->wireless_ready && pacing_state()->paused &&
        (mode_state()->mode == MODE_BLUETOOTH || mode_state()->mode == MODE_FIXED_CLOCK))
        task_delay(2);
}

static void check_cable(void)
{
    if (charger_active())
        link_flags_set(CABLE_PRESENT);
    else
        link_flags_clear(USB_HOST);
    if (!link_flags_test(USB_HOST) || !link_flags_test(PEER_LINKED))
        return;
    if (mode_state()->mode == MODE_SWITCH && cable_state()->phase < 3)
        return;
    bluetooth_disconnect();
    connection_set_wireless_ready(0);
    connection_set_hid_ready(0);
    connection_set_disconnect_pending(0);
    task_state.service_time = 0;
    connection_set_wired_requested(0);
    report_flags_clear(SWITCH_DETACH);
    mode_state_set_pending(IDLE_MODE);
    post(BT_CABLE);
}

static void save_wake(void)
{
    /* The writer populates only the five fields used at startup. The
     * remaining record bytes retain their previous stack contents. */
    uint8_t settings[sizeof(SettingsRecord)];
    settings[offsetof(SettingsRecord, signature)] = SETTINGS_SIGNATURE;
    settings[offsetof(SettingsRecord, option)] = settings_state()->startup_option;
    settings[offsetof(SettingsRecord, slot)] = settings_startup_slot();
    settings[offsetof(SettingsRecord, rumble)] = rumble_profile();
    settings[offsetof(SettingsRecord, wake)] = settings_state()->wake_variant;
    records_write(RECORD_SETTINGS, settings, sizeof settings);
}

static void hid_connected(void)
{
    connection_set_disconnect_pending(1);
    task_state.service_time = 0;
    switch_set_usb(0);
    if (settings_state()->wake_variant == WAKE_ALTERNATE) {
        settings_set_wake_variant(WAKE_STANDARD);
        link_flags_set(WAKE_CHANGED);
        link_flags_clear(ALTERNATE_WAKE);
        save_wake();
    }
    switch (mode_state()->mode) {
        case MODE_SWITCH:
            switch_set_report_id(SWITCH_SIMPLE);
            switch_set_startup(100);
            break;
        case MODE_FIXED_CLOCK:
            link_flags_set(PEER_LINKED);
            indicator_set_profile_mask(1);
            break;
        case MODE_BLUETOOTH:
            link_flags_set(PEER_LINKED);
            indicator_set_profile_mask(3);
            break;
    }
    if (mode_state()->request != OUTGOING_CONNECTION)
        pacing_set_delay(0);
    else {
        if (!pacing_state()->pending)
            pacing_set_delay(100);
    }
}

static void update_hid(void)
{
    uint8_t online = connection_state()->hid_ready;
    uint8_t pending = connection_state()->disconnect_pending;
    if (!online) {
        if (pending & 1) {
            mode_state_set_request(OUTGOING_CONNECTION);
            rumble_set_motor(0, 0);
            rumble_set_motor(1, 0);
        }
        connection_set_disconnect_pending(0);
    } else if (!(pending & 1)) {
        hid_connected();
    } else if (pacing_count_delay() && !pacing_state()->pending) {
        hci_command(&hci_commands[SNIFF_MODE], connection_state()->handle, 12, 6, 2, 0);
    }
}

static void send_xbox(void)
{
    typedef struct {
        HidInputHeader header;
        XboxReport input;
    } Packet;
    Packet *packet = malloc(50);
    hid_input_header(sizeof packet->input, &packet->header);
    const volatile uint8_t *report = (const volatile uint8_t *)&gamepad_reports()->current.xbox;
    uint8_t *input = (uint8_t *)&packet->input;
    for (size_t i = 0; i < sizeof packet->input; ++i)
        input[i] = report[i];
    hci_send_acl((const uint8_t *)packet + 1, packet->header.acl_size[0] + 4);
    pacing_set_sent(pacing_state()->sent + 1);
    free(packet);
    pacing_set_timeout(30);
}

static void send_switch(void)
{
    unsigned mode = switch_state()->report_id;
    if (mode == SWITCH_EXTENDED) {
        link_flags_clear(SWITCH_PAGE);
        return;
    }
    if (mode != SWITCH_SIMPLE) {
        link_flags_clear(SWITCH_PAGE);
        switch_send_standard();
        pacing_set_timeout(30);
        return;
    }
    typedef struct {
        HidInputHeader header;
        SimpleReport input;
    } Packet;
    Packet *packet = malloc(100);
    switch_set_hid_length(sizeof packet->input);
    hid_input_header(sizeof packet->input, &packet->header);
    const volatile uint8_t *report = (const volatile uint8_t *)&gamepad_reports()->simple.simple;
    uint8_t *input = (uint8_t *)&packet->input;
    input[0] = SWITCH_SIMPLE;
    for (size_t i = 1; i < sizeof packet->input; i++)
        input[i] = report[i];
    const uint8_t *data = (const uint8_t *)packet + 1;
    unsigned length = packet->header.acl_size[0] + 4;
    if (switch_state()->usb) {
        usb_send_report(data, length);
    } else {
        hci_send_acl(data, length);
        pacing_set_sent(pacing_state()->sent + 1);
    }
    free(packet);
    pacing_set_timeout(30);
    if (switch_count_startup()) {
        indicator_set_profile_mask(1);
        link_flags_set(PEER_LINKED);
        link_flags_clear(SWITCH_PAGE);
    }
}

static void send_report(void)
{
    uint32_t completed = pacing_state()->completed;
    uint32_t sent = pacing_state()->sent;
    if (sent > completed + 2) {
        unsigned outstanding = pacing_state()->outstanding + 1;
        pacing_set_outstanding(outstanding < 6 ? outstanding : 6);
        if (pacing_state()->timeout <= 0)
            pacing_clear_counts();
        return;
    }
    /* The first packet and the next two use distinct pacing intervals. */
    if (!completed && sent) {
        if (sent <= 1)
            task_delay(5);
        else if (sent <= 3)
            task_delay(10);
    }
    if (mode_state()->mode == MODE_SWITCH)
        send_switch();
    else if (mode_state()->mode == MODE_BLUETOOTH)
        send_xbox();
}

static void classic_tick(void)
{
    delayed_connect();
    report_delay();
    check_cable();
    if (connection_state()->wireless_ready != 0) {
        update_hid();
        profiles_save();
        if (connection_state()->hid_ready)
            send_report();
    }
    if (connection_state()->wired_requested != 0) {
        disconnect();
        if (charger_input_present() != 0) {
            mode_reset();
        } else {
            connection_set_wake_delay(0);
            queue_power_off();
        }
    }
    if (mode_state()->pending == RECONNECT_MODE)
        post(BT_CLASSIC);
}

void bluetooth_task(void)
{
    /* Eight mailbox words precede the paging and settings buffers. */
    enum { BT_MESSAGE_WORDS = 8 };
    uint32_t message[BT_MESSAGE_WORDS];
    for (;;) {
        if (task_wait(message) != MESSAGE_RECEIVED)
            continue;
        switch (message[0]) {
            case BT_START:
                start();
                break;
            case BT_CABLE:
                cable_tick();
                break;
            case BT_MODE_CHANGE:
                mode_state_set_pending(BT_MODE_CHANGE);
                break;
            case BT_PAIR:
                pair_link();
                break;
            case BT_CONNECT:
                reconnect();
                break;
            case BT_CLASSIC:
                classic_tick();
                break;
            case BT_POWER_OFF:
                power_off_tick();
                break;
            case BT_FLASHPLAY:
                flashplay_tick();
                break;
        }
    }
}
