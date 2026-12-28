#include "link/bluetooth.h"
#include "link/dongle.h"
#include "reconstruction/catalog.h"
#include "reconstruction/startup.h"
#include "bluetooth/commands.h"
#include "bluetooth/hid_input.h"
#include "bluetooth/host_init.h"
#include "bluetooth/random_page.h"
#include "driver/board_power.h"
#include "driver/board_io.h"
#include "usb/endpoint.h"
#include "driver/br23.h"
#include "driver/shutdown.h"
#include "input/gamepad.h"
#include "link/board.h"
#include "link/mode.h"
#include "link/peer.h"
#include "reconstruction/ram.h"
#include "storage/profiles.h"
#include "storage/records.h"
#include "switch/report.h"
#include "system/heap.h"
#include "system/message.h"
#include <stdbool.h>

const AdvertisedName advertised_name = {20, 9, "Flydigi Vader 5 Pro"};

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
static volatile Controller *const shared = &controller;

static void post(BluetoothEvent event)
{
    task_post(catalog.bt_main_name, event, 0, NULL);
}

static void set_request(bool pair)
{
    /* The BR23 loop keeps the wake selector live through both request paths. */
    __asm__ volatile("" : : "r"(WAKE_MODE));
    controller.mode_request = pair ? INCOMING_CONNECTION : OUTGOING_CONNECTION;
    controller.indicator_period = pair ? PAIR_INTERVAL : CONNECT_INTERVAL;
    controller.service_requested = 1;
}

static inline void restore_connection(bool request)
{
    switch (controller.mode) {
        case MODE_FIXED_CLOCK:
            shared->profile_mask = 1;
            break;
        case MODE_BLUETOOTH:
            controller.profile_mask = 3;
            break;
        case MODE_SWITCH:
            controller.profile_mask = 15;
            break;
        case MODE_FLASHPLAY:
            controller.profile_mask = 15;
            controller.flashplay.connect = LE_CONNECT_REQUEST;
            break;
    }
    controller.mode_delay = 0;
    if (request)
        controller.mode_flags |= CONNECT_REQUEST;
    set_request(false);
    controller.pending_mode = PENDING_CONNECT;
    post(BT_CONNECT);
}

static void restore_pairing(void)
{
    switch (controller.mode) {
        case MODE_FIXED_CLOCK:
            if (controller.alternate_peer) {
                controller.peer_option = 10;
                controller.profile_mask = 2;
            } else {
                controller.profile_mask = 1;
            }
            break;
        case MODE_BLUETOOTH:
            controller.profile_mask = 3;
            break;
        case MODE_SWITCH:
            controller.profile_mask = 15;
            break;
        case MODE_FLASHPLAY:
            /* A restored Flashplay pairing reasserts the active transport. */
            shared->mode = MODE_FLASHPLAY;
            controller.profile_mask = 15;
            controller.flashplay.pair = 1;
            controller.flashplay.connect = LE_PAIR_REQUEST;
            controller.mode_request = INCOMING_CONNECTION;
            shared->indicator_period = PAIR_INTERVAL;
            goto post_pair;
    }
    controller.wireless_selected = 1;
    controller.mode_request = INCOMING_CONNECTION;
    controller.indicator_period = PAIR_INTERVAL;
post_pair:
    controller.service_requested = 1;
    controller.pending_mode = PENDING_PAIR;
    post(BT_PAIR);
}

static inline bool pairing_held(void)
{
    if (++controller.mode_delay == 1)
        task_delay(3);
    return controller.mode_delay >= PAIR_TICKS;
}

static void select_startup(void)
{
    if (controller.buttons & (1u << PAD_HOME)) {
        if (pairing_held())
            controller.wireless_selected = 1;
        if (controller.wireless_selected == 1) {
            controller.mode_request = INCOMING_CONNECTION;
            controller.indicator_period = PAIR_INTERVAL;
            controller.service_requested = 1;
            controller.pending_mode = PENDING_PAIR;
            post(BT_PAIR);
        }
    } else if (controller.mode_delay >= 3) {
        controller.mode_delay = 0;
        controller.mode_flags |= CONNECT_REQUEST;
        set_request(false);
        controller.pending_mode = PENDING_CONNECT;
        if (controller.mode == MODE_FLASHPLAY)
            shared->flashplay.connect = LE_CONNECT_REQUEST;
        else
            controller.flashplay.connect = 0;
        post(BT_CONNECT);
    } else if (controller.input_power && !controller.pending_mode) {
        controller.mode = MODE_SWITCH;
        controller.pending_mode = IDLE_MODE;
        post(BT_CABLE);
    }
}

static void start(void)
{
    records_read(RECORD_NEXT_MODE, &next_mode, sizeof next_mode);
    controller.restored_action = 0;
    if (next_mode.signature == MODE_SIGNATURE) {
        controller.mode = next_mode.mode;
        controller.restored_action = next_mode.action;
        next_mode.word = 0;
        records_write(RECORD_NEXT_MODE, &next_mode, sizeof next_mode);
        switch (controller.restored_action) {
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
    if (!controller.pending_mode)
        post(BT_START);
}

static void queue_power_off(void)
{
    controller.pending_mode = WAKE_MODE;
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
    controller.link_state = 0;
    board_disconnect_usb();
    shared->flags &= ~USB_HOST;
    shared->flags &= ~PEER_LINKED;
    controller.indicator_mode = 1;
    shared->flags |= CABLE_PRESENT;
}

static void cable_removed(void)
{
    if (__builtin_expect(!controller.link_state, 0))
        return;
    if (controller.mode == MODE_SWITCH) {
        if ((controller.report_flags & SWITCH_DETACH) ||
            (controller.report_flags & SWITCH_SUSPEND)) {
            controller.report_flags &= ~SWITCH_DETACH;
            controller.report_flags &= ~SWITCH_SUSPEND;
            task_delay(2);
            queue_power_off();
            return;
        }
        if ((shared->flags & RESUME_CLASSIC) || !controller.mode_hold) {
            shared->flags &= ~RESUME_CLASSIC;
            controller.pending_mode = PENDING_CONNECT;
            records_save_mode(PENDING_CONNECT);
            task_delay(1);
            mode_reset();
            return;
        }
        if (controller.usb_phase < 3) {
            task_delay(1);
            mode_reset();
            return;
        }
        leave_usb();
        /* The Switch path samples the vendor session twice after detach. */
        if ((shared->flags & VENDOR_SESSION) && (shared->flags & VENDOR_SESSION)) {
            task_delay(10);
            mode_reset();
        }
    } else {
        leave_usb();
    }
    controller.pending_mode = PENDING_CONNECT;
    post(BT_CONNECT);
}

static void cable_button(void)
{
    if (controller.mode != MODE_FIXED_CLOCK && controller.mode != MODE_SWITCH &&
        controller.mode != MODE_BLUETOOTH && controller.mode != MODE_FLASHPLAY)
        return;
    controller.mode_flags = controller.buttons;
    if (controller.buttons & (1u << PAD_HOME)) {
        if (pairing_held())
            controller.wireless_selected = 1;
        if (controller.wireless_selected == 1) {
            set_request(true);
            save_and_reset(PENDING_PAIR);
        }
    } else if (controller.mode_delay >= 2) {
        controller.mode_delay = 0;
        controller.mode_flags |= CONNECT_REQUEST;
        set_request(false);
        save_and_reset(PENDING_CONNECT);
    } else if (controller.input_power) {
        if (!(GPIO_A->input & (1u << 15)))
            (void)GPIO_A->input;
        if (!controller.pending_mode) {
            controller.mode = MODE_SWITCH;
            controller.pending_mode = IDLE_MODE;
            post(BT_CABLE);
        }
    }
}

static void cable_tick(void)
{
    profiles_save();
    if (!controller.input_power) {
        cable_removed();
        return;
    }
    task_delay(1);
    if (!controller.link_state) {
        cable_button();
    } else if (shared->flags & USB_HOST) {
        controller.wired_requested = 0;
        controller.indicator_mode = 0;
        if (controller.mode == MODE_SWITCH && controller.usb_phase >= 3 &&
            (controller.report_flags & SWITCH_DETACH) && (controller.buttons & (1u << PAD_HOME))) {
            controller.link_state = 0;
            board_disconnect_usb();
            controller.report_flags &= ~SWITCH_DETACH;
            shared->flags &= ~USB_HOST;
            shared->flags &= ~PEER_LINKED;
            shared->flags |= CABLE_PRESENT;
            controller.pending_mode = PENDING_CONNECT;
            post(BT_CONNECT);
        }
    }
    if (controller.pending_mode == IDLE_MODE)
        post(BT_CABLE);
}

static void schedule_classic(void)
{
    controller.service_requested = 1;
    controller.pending_mode = RECONNECT_MODE;
    controller.report_interval = 1;
    post(BT_CLASSIC);
}

static uint8_t select_peer(void)
{
    uint8_t mode = shared->mode;
    startup.board.pairing = PAIRING_INITIAL;
    if (mode == MODE_BLUETOOTH) {
        COPY_PEER(&controller.peers[PEER_BLUETOOTH]);
    } else if (mode == MODE_SWITCH) {
        COPY_PEER(&controller.peers[PEER_SWITCH]);
    } else if (mode == MODE_FIXED_CLOCK) {
        if (controller.alternate_peer) {
            COPY_PEER(&controller.peers[PEER_ALTERNATE]);
        } else {
            controller.peer_option = 0;
            COPY_PEER(&controller.peers[PEER_PRIMARY]);
        }
    } else {
        return mode;
    }
    /* The selected transport may change while ROM copies the peer. */
    return shared->mode;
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
            /* Keep the peer byte live through the request and delay choices.
             * The enable flag needs a Boolean even for noncanonical bytes. */
            unsigned peer = controller.alternate_peer;
            result.request = peer ? OUTGOING_CONNECTION : INCOMING_CONNECTION;
            __asm__("" : "+r"(peer) : "r"(result.request));
            result.incoming = !peer;
            result.delay = peer ? 0 : 200;
            __asm__("" : "+r"(peer) : "r"(result.delay));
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
    shared->peer_state = 0;
    shared->control_ready = 0;
}

static void restart_flashplay(void)
{
    host_restart();
    post(BT_FLASHPLAY);
}

static void prepare_classic(bool incoming)
{
    controller.incoming_link = incoming;
    controller.report_interval = 1;
    controller.wireless_ready = 0;
    controller.hid_ready = 0;
    controller.disconnect_pending = 0;
}

static inline void start_classic(bool pair)
{
    shared->flags &= ~PEER_LINKED;
    host_start();
    if (pair)
        controller.wireless_selected = 1;
    controller.link_pending = 1;
    controller.reconnect_time = 0;
    if (pair)
        controller.mode_request = INCOMING_CONNECTION;
    controller.indicator_period = pair ? PAIR_INTERVAL : CONNECT_INTERVAL;
    schedule_classic();
}

/* Pairing samples the transport after closing the previous control
 * channel. Reconnection has already selected a peer at that point. */
static void pair_link(void)
{
    clear_peer();
    uint8_t mode = shared->mode;
    startup.board.pairing = PAIRING_REQUESTED;
    if (__builtin_expect(mode == MODE_FLASHPLAY, 0)) {
        restart_flashplay();
        return;
    }
    shared->flashplay.connect = 0;
    prepare_classic(true);
    start_classic(true);
}

static void reconnect(void)
{
    uint8_t mode = select_peer();
    clear_peer();
    if (__builtin_expect(mode == MODE_FLASHPLAY, 1)) {
        restart_flashplay();
        return;
    }
    prepare_classic(false);
    controller.flashplay.connect = 0;
    ConnectionPolicy policy = reconnect_policy(mode);
    controller.connect_enabled = policy.enabled;
    controller.connect_delay = policy.delay;
    controller.wireless_selected = policy.incoming;
    controller.incoming_link = policy.incoming;
    controller.mode_request = policy.request;
    start_classic(false);
}

static void flashplay_tick(void)
{
    task_delay(1);
    profiles_save();
    if (controller.peer_state) {
        shared->flags |= PEER_LINKED;
    } else {
        shared->flags &= ~PEER_LINKED;
        if (controller.peer_delay && !--controller.peer_delay)
            controller.peer_state = 1;
    }
    if (controller.wired_requested) {
        if (controller.input_power) {
            mode_reset();
        } else {
            if (controller.peer_state) {
                controller.peer_state = 0;
                controller.control_ready = 0;
                /* PI32v2 passes an aggregate through a pointer to its outgoing
                 * copy. The HCI handle field therefore carries the low half
                 * of a stack address, including for a valid LE handle. */
                hci_command(&catalog.hci_commands[DISCONNECT], controller.le_handle, 0x13);
            }
            shared->pending_mode = WAKE_MODE;
            shared->wake_delay = 0xff00;
            post(BT_POWER_OFF);
        }
    }
    if (controller.pending_mode == RECONNECT_MODE)
        post(BT_FLASHPLAY);
}

static inline void disconnect(void)
{
    if (controller.disconnect_pending) {
        controller.disconnect_pending = 0;
        controller.hid_ready = 0;
        controller.wireless_ready = 0;
        bluetooth_disconnect();
    }
}

static void power_off_tick(void)
{
    shared->flags &= ~PEER_LINKED;
    controller.pending_mode = WAKE_MODE;
    profiles_save();
    disconnect();
    controller.wake_delay++;
    task_delay(1);
    if (board_home_released()) {
        if (shared->flags & WAKE_CHANGED) {
            shared->flags &= ~WAKE_CHANGED;
            mode_reset();
        }
        if (shared->flags & CABLE_PRESENT)
            mode_reset();
        if (controller.wake_delay < 81)
            goto retry;
    } else if (controller.wake_delay < 1000) {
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
    if (controller.wireless_ready) {
        controller.connect_delay = 0;
        return;
    }
    if (!controller.connect_delay || --controller.connect_delay)
        return;
    controller.wireless_selected = 0;
    controller.incoming_link = 0;
    hci_command(&catalog.hci_commands[WRITE_SCAN_ENABLE], 0);
    controller.mode_request = OUTGOING_CONNECTION;
    if (!(controller.mode_flags & CONNECT_REQUEST)) {
        shared->flags &= ~SWITCH_PAGE;
    } else if (controller.mode == MODE_SWITCH) {
        shared->flags |= SWITCH_PAGE;
        shared->flags |= PEER_CONNECTING;
        uint8_t peer[6];
        read_page_address(peer);
        radio_random_page(peer, 1400);
        controller.retry_ticks = 200;
        controller.retry_phase = RETRY_PAGE;
        return;
    } else {
        controller.mode_flags &= ~CONNECT_REQUEST;
    }
    bluetooth_connect();
}

static void wait_interval(int ticks)
{
    task_delay(ticks);
    int32_t left = controller.acl_timeout;
    /* Form the difference before selecting the saturated result. */
    int32_t rest = (int32_t)((uint32_t)left - (uint32_t)ticks);
    controller.acl_timeout = left >= ticks ? rest : 0;
}

static void report_delay(void)
{
    unsigned interval = controller.report_interval;
    if (interval >= 4) {
        wait_interval(5);
    } else if (interval == 3) {
        wait_interval(4);
    } else if (__builtin_expect(interval >= 2, 1)) {
        wait_interval(3);
    } else {
        task_delay(1);
        int32_t timeout = shared->acl_timeout;
        shared->acl_timeout = timeout ? (int32_t)((uint32_t)timeout - 1) : 0;
        if (controller.mode == MODE_SWITCH && !(++controller.switch_divider & 1))
            task_delay(1);
    }
    if (controller.wireless_ready && controller.input_paused_for_update &&
        (controller.mode == MODE_BLUETOOTH || controller.mode == MODE_FIXED_CLOCK))
        task_delay(2);
}

static void check_cable(void)
{
    if (controller.charge_active)
        shared->flags |= CABLE_PRESENT;
    else
        shared->flags &= ~USB_HOST;
    if (!(shared->flags & USB_HOST) || !(shared->flags & PEER_LINKED))
        return;
    if (controller.mode == MODE_SWITCH && controller.usb_phase < 3)
        return;
    bluetooth_disconnect();
    controller.wireless_ready = 0;
    controller.hid_ready = 0;
    controller.disconnect_pending = 0;
    controller.service_time = 0;
    controller.wired_requested = 0;
    controller.report_flags &= ~SWITCH_DETACH;
    controller.pending_mode = IDLE_MODE;
    post(BT_CABLE);
}

static void save_wake(void)
{
    /* The writer populates only the five fields used at startup. The
     * remaining record bytes retain their previous stack contents. */
    uint8_t settings[sizeof(SettingsRecord)];
    settings[offsetof(SettingsRecord, signature)] = SETTINGS_SIGNATURE;
    settings[offsetof(SettingsRecord, option)] = controller.startup_option;
    settings[offsetof(SettingsRecord, slot)] = startup.runtime.startup_slot;
    settings[offsetof(SettingsRecord, rumble)] = controller.rumble.profile;
    settings[offsetof(SettingsRecord, wake)] = controller.wake_variant;
    records_write(RECORD_SETTINGS, settings, sizeof settings);
}

static void hid_connected(void)
{
    controller.disconnect_pending = 1;
    controller.service_time = 0;
    controller.switch_usb = 0;
    if (controller.wake_variant == WAKE_ALTERNATE) {
        controller.wake_variant = WAKE_STANDARD;
        shared->flags |= WAKE_CHANGED;
        shared->flags &= ~ALTERNATE_WAKE;
        save_wake();
    }
    switch (controller.mode) {
        case MODE_SWITCH:
            controller.switch_mode = SWITCH_SIMPLE;
            controller.switch_startup = 100;
            break;
        case MODE_FIXED_CLOCK:
            shared->flags |= PEER_LINKED;
            controller.profile_mask = 1;
            break;
        case MODE_BLUETOOTH:
            shared->flags |= PEER_LINKED;
            controller.profile_mask = 3;
            break;
    }
    if (controller.mode_request != OUTGOING_CONNECTION)
        controller.report_delay = 0;
    else {
        /* Load the delay before testing the report latch. */
        unsigned pending = controller.report_pending;
        __asm__("" : : "r"(100), "r"(pending));
        if (!pending)
            controller.report_delay = 100;
    }
}

static void update_hid(void)
{
    uint8_t online = controller.hid_ready;
    uint8_t pending = controller.disconnect_pending;
    if (!online) {
        /* Test the low bit in each path after reading the online latch. */
        __asm__("" : "+r"(pending));
        if (pending & 1) {
            controller.mode_request = OUTGOING_CONNECTION;
            controller.motors[0] = 0;
            controller.motors[1] = 0;
        }
        controller.disconnect_pending = 0;
    } else if (!(pending & 1)) {
        hid_connected();
    } else if (controller.report_delay && !--controller.report_delay &&
               !controller.report_pending) {
        hci_command(&catalog.hci_commands[SNIFF_MODE], controller.connection_handle, 12, 6, 2, 0);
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
    const volatile uint8_t *report = (const volatile uint8_t *)&shared->report_current.xbox;
    uint8_t *input = (uint8_t *)&packet->input;
    for (size_t i = 0; i < sizeof packet->input; ++i)
        input[i] = report[i];
    hci_send_acl((const uint8_t *)packet + 1, packet->header.acl_size[0] + 4);
    controller.acl_sent++;
    free(packet);
    controller.acl_timeout = 30;
}

static void send_switch(void)
{
    unsigned mode = controller.switch_mode;
    if (mode == SWITCH_EXTENDED) {
        shared->flags &= ~SWITCH_PAGE;
        return;
    }
    /* The extended report bypasses the simple-report decision. */
    __asm__ volatile("" : "+r"(mode));
    if (mode != SWITCH_SIMPLE) {
        shared->flags &= ~SWITCH_PAGE;
        switch_send_standard();
        controller.acl_timeout = 30;
        return;
    }
    typedef struct {
        HidInputHeader header;
        SimpleReport input;
    } Packet;
    Packet *packet = malloc(100);
    controller.hid_length = sizeof packet->input;
    hid_input_header(sizeof packet->input, &packet->header);
    const volatile uint8_t *report = (const volatile uint8_t *)&shared->report_simple.simple;
    uint8_t *input = (uint8_t *)&packet->input;
    /* Emit the ID locally and read the remaining bytes in report order. */
    size_t i = 0;
    uint8_t value = SWITCH_SIMPLE;
    for (;;) {
        input[i] = value;
        if (i == sizeof packet->input - 1)
            break;
        value = report[++i];
    }
    const uint8_t *data = (const uint8_t *)packet + 1;
    unsigned length = packet->header.acl_size[0] + 4;
    if (controller.switch_usb) {
        usb_send_report(data, length);
    } else {
        hci_send_acl(data, length);
        controller.acl_sent++;
    }
    free(packet);
    controller.acl_timeout = 30;
    if (controller.switch_startup && !--controller.switch_startup) {
        controller.profile_mask = 1;
        shared->flags |= PEER_LINKED;
        shared->flags &= ~SWITCH_PAGE;
    }
}

static void send_report(void)
{
    uint32_t completed = shared->acl_completed;
    uint32_t sent = shared->acl_sent;
    if (sent > completed + 2) {
        if (++controller.outstanding >= 6)
            controller.outstanding = 6;
        if (controller.acl_timeout <= 0)
            controller.acl_completed = controller.acl_sent = 0;
        return;
    }
    /* The first packet and the next two use distinct pacing intervals. */
    if (!completed && sent) {
        if (sent <= 1)
            task_delay(5);
        else if (sent <= 3)
            task_delay(10);
    }
    if (controller.mode == MODE_SWITCH)
        send_switch();
    else if (controller.mode == MODE_BLUETOOTH)
        send_xbox();
}

static void classic_tick(void)
{
    delayed_connect();
    report_delay();
    check_cable();
    if (__builtin_expect(controller.wireless_ready != 0, 1)) {
        update_hid();
        profiles_save();
        if (controller.hid_ready)
            send_report();
    }
    if (__builtin_expect(controller.wired_requested != 0, 0)) {
        disconnect();
        if (__builtin_expect(controller.input_power != 0, 1)) {
            mode_reset();
        } else {
            controller.wake_delay = 0;
            queue_power_off();
        }
    }
    if (controller.pending_mode == RECONNECT_MODE)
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
                controller.pending_mode = BT_MODE_CHANGE;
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
