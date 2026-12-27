#include "bluetooth/host.h"
#include "bluetooth/acl_receive.h"
#include "bluetooth/bytes.h"
#include "bluetooth/commands.h"
#include "bluetooth/host_init.h"
#include "bluetooth/le_command.h"
#include "bluetooth/le_link.h"
#include "bluetooth/smp.h"
#include "link/bluetooth.h"
#include "reconstruction/literals.h"
#include "reconstruction/ram.h"
#include "system/fault.h"
#include "system/message.h"
#include "system/task_config.h"
#include "system/heap.h"
#include <stdbool.h>
#include <string.h>

enum {
    HOST_STOP = 0x400005,
    FIRST_LE_HANDLE = 80,
    REPORT_SNIFF = 1u << 13,
};

enum {
    CONNECTION_COMPLETE = 0x03,
    CONNECTION_REQUEST = 0x04,
    DISCONNECTION_COMPLETE = 0x05,
    AUTHENTICATION_COMPLETE = 0x06,
    ENCRYPTION_CHANGE = 0x08,
    COMPLETED_PACKETS = 0x13,
    MODE_CHANGE = 0x14,
    PIN_REQUEST = 0x16,
    KEY_REQUEST = 0x17,
    KEY_NOTIFICATION = 0x18,
    IO_CAPABILITY_REQUEST = 0x31,
    USER_CONFIRMATION_REQUEST = 0x33,
    LE_META = 0x3e,
};

static void connect_hid(void)
{
    controller.channels.last = 0x3f;
    controller.channel_service = PSM_HID_CONTROL;
    channels_connect(PSM_HID_CONTROL);
}

static void connection_complete(const uint8_t *event)
{
    controller.connection_handle = event[3];
    if (event[2]) {
        if (controller.mode == MODE_SWITCH && controller.flags & SWITCH_PAGE) {
            bluetooth_disconnect();
            controller.flags |= RETRY_DISCONNECT;
            controller.retry_action = RETRY_PAGE;
            controller.retry_delay = 10;
        }
        return;
    }

    controller.retry_phase = 0;
    if (controller.mode_request != OUTGOING_CONNECTION) {
        if (controller.mode == MODE_BLUETOOTH) {
            hci_command(&hci_commands[CHANGE_PACKET_TYPE], controller.connection_handle, 0x3318);
            hci_command(&hci_commands[WRITE_LINK_POLICY], controller.connection_handle, 5);
        }
        return;
    }

    task_delay(1);
    if ((controller.link_key[0] == 1 && controller.link_key[1] == 1) ||
        (event[9] == 0xaa && event[10] == 0x55)) {
        connect_hid();
        return;
    }
    task_delay(6);
    if (controller.mode == MODE_BLUETOOTH) {
        hci_command(&hci_commands[WRITE_LINK_POLICY], controller.connection_handle, 15);
        task_delay(2);
    }
    if (controller.link_pending)
        hci_command(&hci_commands[REQUEST_AUTHENTICATION], controller.connection_handle);
}

static void disconnected(const uint8_t *event)
{
    enum {
        TIMEOUT = 8,
        REMOTE_USER = 19,
        REMOTE_POWER_OFF = 21,
        LOCAL_HOST = 22,
        LMP_TIMEOUT = 34
    };
    if (bt_read16(event, 3) == controller.le_handle.value) {
        controller.interrupt_state = 0;
        controller.control_state = 0;
        controller.le_subscribed = 0;
        controller.peer_state = 0;
        controller.advertising_step = 0;
    } else {
        controller.hid_ready = 0;
        controller.wireless_ready = 0;
        /* The USB worker can sample a wired request while the user task
         * is still waiting for the wireless selection to clear. */
        volatile Controller *pad = &controller;
        unsigned reason = event[5];
        if (reason == REMOTE_USER) {
            if (!(pad->flags & SWITCH_PAGE) && !(pad->flags & PEER_CONNECTING) &&
                !(pad->flags & USB_HOST))
                pad->wired_requested = 1;
            pad->wireless_selected = 0;
        } else {
            pad->wireless_selected = 0;
            if (reason == LMP_TIMEOUT)
                pad->disconnect_pending = 0;
            if (reason == REMOTE_POWER_OFF || reason == LOCAL_HOST || reason == LMP_TIMEOUT ||
                reason == TIMEOUT)
                pad->wired_requested = 1;
        }
        if (pad->flags & RETRY_DISCONNECT)
            pad->wired_requested = 0;
    }
    host_resume_advertising(event);
}

static void mode_changed(const uint8_t *event)
{
    enum { ACTIVE = 0, SNIFF = 2 };
    controller.report_pending = 1;
    controller.report_delay = 0;
    if (event[2])
        return;
    if (event[5] == ACTIVE) {
        controller.report_flags &= ~REPORT_SNIFF;
    } else if (event[5] == SNIFF) {
        controller.report_flags |= REPORT_SNIFF;
        if (controller.mode == MODE_SWITCH) {
            unsigned interval = bt_read16(event, 6);
            controller.report_interval = interval >= 25   ? 5
                                         : interval >= 17 ? 4
                                         : interval >= 16 ? 2
                                                          : 1;
        }
    }
}

static void completed_packets(const uint8_t *event)
{
    unsigned handle = bt_read16(event, 3);
    if (handle == controller.le_handle.value) {
        if (controller.le_outstanding)
            controller.le_outstanding -= event[5];
    } else if (handle == controller.connection_handle) {
        controller.acl_completed++;
        if (controller.outstanding)
            controller.outstanding--;
    }
}

static void encryption_changed(const uint8_t *event)
{
    if (event[3] != controller.connection_handle || controller.mode_request != OUTGOING_CONNECTION)
        return;
    task_delay(10);
    connect_hid();
    if ((controller.mode == MODE_SWITCH || controller.mode == MODE_BLUETOOTH) &&
        controller.mode_flags & CONNECT_REQUEST) {
        controller.mode_flags &= ~CONNECT_REQUEST;
        controller.retry_phase = RETRY_WAIT;
        controller.retry_ticks = 40;
    }
}

static void le_event(const uint8_t *event)
{
    enum { CONNECTED = 1, UPDATE_COMPLETE = 3, LONG_TERM_KEY_REQUEST = 5 };
    switch (event[2]) {
        case CONNECTED:
            controller.peer_address_type = event[7];
            bt_reverse(event + 8, controller.peer_address, 6);
            smp_select_peer();
            controller.le_handle.value = bt_read16(event, 4) & 0xfff;
            task_delay(1);
            if (controller.flashplay.connect == 3) {
                controller.wireless_ready = 1;
                controller.peer_state = 1;
                task_post(bt_main_name, BT_LE_CONNECTED, 0, NULL);
            }
            controller.host->state = HOST_ACTIVE;
            break;
        case UPDATE_COMPLETE:
            le_hold_connection(bt_read16(event, 4));
            break;
        case LONG_TERM_KEY_REQUEST:
            controller.host->state = HOST_ACTIVE;
            hci_command(&hci_commands[LE_LONG_TERM_KEY_REPLY], controller.le_handle.value,
                        controller.local_key);
            if (controller.flashplay.connect == 1)
                smp_distribute();
            break;
    }
}

static void host_event(const uint8_t *event)
{
    switch (event[0]) {
        case CONNECTION_COMPLETE:
            connection_complete(event);
            break;
        case CONNECTION_REQUEST:
            if (event[11] == 1) {
                controller.connect_delay = 0;
                bt_reverse(event + 2, controller.peer_address, 6);
                hci_command(&hci_commands[ACCEPT_CONNECTION], controller.peer_address, 1);
            }
            break;
        case DISCONNECTION_COMPLETE:
            disconnected(event);
            break;
        case AUTHENTICATION_COMPLETE:
            if (event[2])
                hci_command(&hci_commands[LINK_KEY_NEGATIVE_REPLY], controller.peer_address);
            else
                hci_command(&hci_commands[SET_CONNECTION_ENCRYPTION], controller.connection_handle,
                            1);
            break;
        case ENCRYPTION_CHANGE:
            encryption_changed(event);
            break;
        case COMPLETED_PACKETS:
            completed_packets(event);
            break;
        case MODE_CHANGE:
            mode_changed(event);
            break;
        case PIN_REQUEST:
            hci_command(&hci_commands[PIN_CODE_REPLY], controller.peer_address,
                        sizeof literals.pin_reply.pin, (const uint8_t *)&literals.pin_reply);
            break;
        case KEY_REQUEST:
            hci_command(&hci_commands[LINK_KEY_REPLY], controller.peer_address,
                        controller.link_key);
            break;
        case KEY_NOTIFICATION:
            memcpy(controller.link_key, event + 8, sizeof controller.link_key);
            controller.profile_dirty = 1;
            break;
        case IO_CAPABILITY_REQUEST:
            hci_command(&hci_commands[IO_CAPABILITY_REPLY], controller.peer_address, 3, 0, 4);
            break;
        case USER_CONFIRMATION_REQUEST:
            hci_command(&hci_commands[USER_CONFIRMATION_REPLY], controller.peer_address);
            break;
        case LE_META:
            le_event(event);
            break;
    }

    /* Any event advances the startup sequence while it is active. */
    if (controller.host->state == HOST_INITIALIZING) {
        controller.host->command++;
        host_initialize();
    }
}

static HciHost *new_host(void)
{
    enum { ARENA_BYTES = 2048, EVENT_BYTES = 512 };
    HciHost *host = malloc(sizeof *host);
    controller.host = host;
    if (host) {
        memset(host, 0, sizeof *host);
        /* The active host may change while an arena or its buffer
         * pool is being initialized. Publish each result to its owner. */
        void *arena = malloc(ARENA_BYTES);
        controller.host->memory = arena;
        if (arena) {
            memset(arena, 0, ARENA_BYTES);
            BufferPool *events = buffer_init(controller.host->memory, EVENT_BYTES);
            host = controller.host;
            host->events = events;
            if (events)
                return host;
        }
    }
    cpu_assert_debug();
    for (;;) {
    }
}

void host_acl(uint8_t *packet, uint16_t length)
{
    if (packet[0] == controller.connection_handle)
        classic_acl(packet, length);
    else
        le_acl(packet, length);
}

void host_task(void)
{
    Message message;
    for (;;) {
        if (task_wait(&message) != MESSAGE_RECEIVED)
            continue;
        switch (message.type) {
            case HOST_EVENT: {
                uint8_t *packet = buffer_pop(controller.host->events);
                host_event(packet + 1);
                buffer_release(packet);
                break;
            }
            case HOST_ACL: {
                uint8_t *packet = (uint8_t *)message.arguments[0];
                unsigned handle = bt_read16(packet, 0) & 0xfff;
                host_acl(packet, message.arguments[1]);
                if (handle < FIRST_LE_HANDLE)
                    classic_release_acl(packet);
                else
                    le_release_acl(packet);
                break;
            }
            case HOST_START: {
                channels_reset();
                bool first = !controller.host_ready;
                HciHost *host = first ? new_host() : controller.host;
                host->state = HOST_INITIALIZING;
                host->command = 0;
                host_initialize();
                if (first)
                    controller.host_ready = 1;
                break;
            }
            case HOST_STOP:
                semaphore_post((Semaphore *)message.arguments[0]);
                task_delay(10000);
                break;
        }
    }
}
