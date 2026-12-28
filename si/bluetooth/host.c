#include "bluetooth/host.h"
#include "bluetooth/acl_receive.h"
#include "bluetooth/aes128.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/controller.h"
#include "bluetooth/host_event.h"
#include "bluetooth/host_init.h"
#include "bluetooth/le_command.h"
#include "bluetooth/le_link.h"
#include "bluetooth/le_packet.h"
#include "bluetooth/smp.h"
#include "bluetooth/smp_block.h"
#include "bluetooth/transport.h"
#include "link/bluetooth.h"
#include "reconstruction/catalog.h"
#include "reconstruction/initial.h"
#include "reconstruction/ram.h"
#include "system/fault.h"
#include "system/heap.h"
#include "system/message.h"
#include "system/task.h"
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

/* The two connection events carry fixed-size arrays at different offsets.
 * Keep the array extent visible and publish the destination from the end. */
#define HCI_STORE_PEER(field)                                                                      \
    do {                                                                                           \
        _Static_assert(sizeof(field) == sizeof controller.peer_address, "HCI peer address");       \
        const uint8_t *address = (field);                                                          \
        for (unsigned i = 0; i < sizeof(field); ++i)                                               \
            controller.peer_address[sizeof(field) - 1 - i] = address[i];                           \
    } while (0)

/* The two halves of a resolvable address are in SMP byte order. Sample
 * both fields before preparing the block for the big-endian AES interface. */
static bool address_matches(const uint8_t address[6], const uint8_t key[SMP_BLOCK_SIZE])
{
    Aes128 aes;
    uint8_t block[SMP_BLOCK_SIZE];
    uint8_t input[SMP_BLOCK_SIZE];
    uint8_t hash[SMP_BLOCK_SIZE];
    const uint8_t expected[3] = {address[5], address[4], address[3]};
    uint8_t actual[3];
    const uint8_t prand[3] = {address[2], address[1], address[0]};

    memset(input, 0, sizeof input);
    input[13] = prand[2];
    input[14] = prand[1];
    input[15] = prand[0];
    memcpy(block, key, sizeof block);
    if (!aes128_init(&aes, block))
        return false;
    memcpy(block, input, sizeof block);
    if (!aes128_encrypt(hash, block, &aes))
        return false;
    smp_reverse_block(hash);
    actual[0] = hash[0];
    actual[1] = hash[1];
    actual[2] = hash[2];
    return !memcmp(expected, actual, sizeof actual);
}

/* Resolvable private addresses are received least significant octet first.
 * Each saved peer is tried against a fresh address snapshot. */
static void select_le_peer(void)
{
    for (int i = 0; i < LE_PEERS; ++i) {
        const LePeer *peer = &controller.le_peers[i];
        uint8_t key[SMP_BLOCK_SIZE];
        for (unsigned j = 0; j < sizeof key; ++j)
            key[sizeof key - 1 - j] = peer->peer_key[j];
        uint8_t address[6];
        for (unsigned j = 0; j < sizeof address; ++j)
            address[j] = controller.peer_address[j];
        /* Keep the local key buffer live at the address check. Four
         * registers are restored after the LE connection delay, before
         * the host can service a pending motor command. */
        __asm__ volatile("" : : "r"(key));
        if (!address_matches(address, key))
            continue;

        FlashplayProfile *profile = &controller.flashplay;
        for (unsigned j = 0; j < sizeof key; ++j)
            profile->peer_key[sizeof key - 1 - j] = key[j];
        for (unsigned j = 0; j < sizeof key; ++j)
            controller.local_key[j] = peer->local_key[j];
        memcpy(profile->local_key, controller.local_key, sizeof profile->local_key);
        memcpy(profile->identity_key, controller.local_key, sizeof profile->identity_key);
        return;
    }
}

/* H4 templates include the packet type. Copy the whole template to
 * the task workspace, then pass the ACL portion to the controller. */
#define SMP_LOAD_REPLY(buffer, form)                                                               \
    do {                                                                                           \
        _Static_assert(sizeof(form) <= sizeof(buffer), "H4 response capacity");                    \
        for (unsigned n = 0; n < sizeof(form); ++n)                                                \
            (buffer)[n] = (form)[n];                                                               \
        const uint8_t *handle = (const uint8_t *)&controller.le_handle.value;                      \
        (buffer)[H4_HANDLE] = handle[0];                                                           \
        (buffer)[H4_HANDLE + 1] = handle[1];                                                       \
        (buffer)[L2CAP_CHANNEL] = SMP_CID;                                                         \
        (buffer)[L2CAP_CHANNEL + 1] = 0;                                                           \
    } while (0)

#define SMP_SEND_REPLY(buffer, form)                                                               \
    do {                                                                                           \
        controller_route_acl((buffer) + H4_HANDLE, sizeof(form) - H4_HANDLE);                      \
        task_delay(1);                                                                             \
    } while (0)

static void distribute_keys(void)
{
    FlashplayProfile *profile = &controller.flashplay;
    /* The profile reader can observe the signature before the flags. */
    volatile FlashplayProfile *shared = profile;
    shared->signature = 0x55;
    shared->flags = 0xaa;
    memcpy(profile->local_key, controller.local_key, sizeof profile->local_key);
    memcpy(profile->identity_key, controller.local_key, sizeof profile->identity_key);
    controller.profile_dirty = 1;

    /* This peripheral uses the same local value in the two key PDUs.
     * The central identification has a zero EDIV and eight random octets. */
    uint8_t reply[SHORT_REPLY];
    SMP_LOAD_REPLY(reply, catalog.smp_encryption_reply);
    for (unsigned i = 0; i < sizeof controller.local_key; ++i)
        reply[SMP_VALUE + i] = controller.local_key[i];
    SMP_SEND_REPLY(reply, catalog.smp_encryption_reply);

    SMP_LOAD_REPLY(reply, catalog.smp_central_reply);
    reply[SMP_VALUE] = 0;
    reply[SMP_VALUE + 1] = 0;
    for (unsigned i = 0; i < 8; ++i)
        reply[SMP_VALUE + 2 + i] = controller.local_key[i];
    SMP_SEND_REPLY(reply, catalog.smp_central_reply);

    SMP_LOAD_REPLY(reply, catalog.smp_identity_reply);
    for (unsigned i = 0; i < sizeof controller.local_key; ++i)
        reply[SMP_VALUE + i] = controller.local_key[i];
    SMP_SEND_REPLY(reply, catalog.smp_identity_reply);

    SMP_LOAD_REPLY(reply, catalog.smp_address_reply);
    reply[SMP_VALUE] = 0;
    for (unsigned i = 0; i < sizeof controller.le_address; ++i)
        reply[SMP_VALUE + 1 + i] = controller.le_address[i];
    SMP_SEND_REPLY(reply, catalog.smp_address_reply);
}

static void connection_complete(const HciConnectionComplete *event)
{
    controller.connection_handle = event->link.handle[0];
    if (__builtin_expect(event->link.status != 0, 1)) {
        /* The user task counts down the retry delay while the host
         * publishes the retry action. Preserve the separate byte writes. */
        volatile Controller *pad = &controller;
        if (controller.mode == MODE_SWITCH && pad->flags & SWITCH_PAGE) {
            bluetooth_disconnect();
            pad->flags |= RETRY_DISCONNECT;
            pad->retry_action = RETRY_PAGE;
            pad->retry_delay = 10;
        }
        return;
    }

    controller.retry_phase = 0;
    if (controller.mode_request != OUTGOING_CONNECTION) {
        if (controller.mode == MODE_BLUETOOTH) {
            hci_command(&catalog.hci_commands[CHANGE_PACKET_TYPE], controller.connection_handle,
                        0x3318);
            hci_command(&catalog.hci_commands[WRITE_LINK_POLICY], controller.connection_handle, 5);
        }
        return;
    }

    task_delay(1);
    if ((controller.link_key[0] == 1 && controller.link_key[1] == 1) ||
        (event->address[4] == 0xaa && event->address[5] == 0x55)) {
        channels_restart(&controller.channels);
        controller.channel_service = PSM_HID_CONTROL;
        channels_connect(PSM_HID_CONTROL);

        return;
    }
    task_delay(6);
    if (controller.mode == MODE_BLUETOOTH) {
        hci_command(&catalog.hci_commands[WRITE_LINK_POLICY], controller.connection_handle, 15);
        task_delay(2);
    }
    if (controller.link_pending)
        hci_command(&catalog.hci_commands[REQUEST_AUTHENTICATION], controller.connection_handle);
}

static void disconnected(const HciDisconnection *event)
{
    enum {
        TIMEOUT = 8,
        REMOTE_USER = 19,
        REMOTE_POWER_OFF = 21,
        LOCAL_HOST = 22,
        LMP_TIMEOUT = 34
    };
    uint16_t handle;
    bt_copy16(&handle, event->link.handle);
    if (handle == controller.le_handle.value) {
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
        unsigned reason = event->reason;
        if (reason == REMOTE_USER) {
            if (!(pad->flags & SWITCH_PAGE) && !(pad->flags & PEER_CONNECTING) &&
                !(pad->flags & USB_HOST))
                pad->wired_requested = 1;
            pad->wireless_selected = 0;
        } else {
            pad->wireless_selected = 0;
            if (reason == REMOTE_POWER_OFF || reason == LOCAL_HOST || reason == TIMEOUT) {
                pad->wired_requested = 1;
            } else if (reason == LMP_TIMEOUT) {
                pad->disconnect_pending = 0;
                pad->wired_requested = 1;
            }
        }
        if (pad->flags & RETRY_DISCONNECT)
            pad->wired_requested = 0;
    }
    host_resume_advertising(event);
}

/* The Switch host groups sniff intervals in eight-slot bands.
 * The 9 to 16 slot band reaches two report ticks only at 16. */
static uint8_t sniff_report_interval(uint16_t interval)
{
    if (interval <= 8)
        return 1;
    return interval <= 16 ? (interval < 16 ? 1 : 2) : (interval <= 24 ? 4 : 5);
}

static void mode_changed(const HciModeChange *event)
{
    enum { ACTIVE = 0, SNIFF = 2 };
    controller.report_pending = 1;
    controller.report_delay = 0;
    if (__builtin_expect(event->link.status != 0, 0))
        return;
    if (event->mode == SNIFF) {
        controller.report_flags |= REPORT_SNIFF;
        if (controller.mode == MODE_SWITCH) {
            uint16_t interval;
            bt_copy16(&interval, event->interval);
            controller.report_interval = sniff_report_interval(interval);
        }
    } else if (event->mode == ACTIVE) {
        controller.report_flags &= ~REPORT_SNIFF;
    }
}

static void completed_packets(const HciCompletedPackets *event)
{
    unsigned handle = event->handle[0] | event->handle[1] << 8;
    if (handle == controller.le_handle.value) {
        if (controller.le_outstanding)
            controller.le_outstanding -= event->count[0];
    } else if (handle == controller.connection_handle) {
        /* The Classic completion path samples the tick counter before
         * publishing the credit. It does not retain the timestamp. */
        (void)runtime.jiffies;
        controller.acl_completed++;
        if (controller.outstanding)
            controller.outstanding--;
    }
}

static void encryption_changed(const HciLinkStatus *event)
{
    if (event->handle[0] != controller.connection_handle ||
        controller.mode_request != OUTGOING_CONNECTION)
        return;
    task_delay(10);
    channels_restart(&controller.channels);
    controller.channel_service = PSM_HID_CONTROL;
    channels_connect(PSM_HID_CONTROL);
    if ((controller.mode == MODE_SWITCH || controller.mode == MODE_BLUETOOTH) &&
        controller.mode_flags & CONNECT_REQUEST) {
        controller.mode_flags &= ~CONNECT_REQUEST;
        controller.retry_phase = RETRY_WAIT;
        controller.retry_ticks = 40;
    }
}

static void le_connected(const HciLeConnection *event)
{
    controller.peer_address_type = event->address_type;
    HCI_STORE_PEER(event->address);
    select_le_peer();
    /* The second byte is visible before the handle flags are masked. */
    bt_copy16(&controller.le_handle.value, event->link.handle);
    controller.le_handle.value &= HANDLE_MASK;
    task_delay(1);
    if (controller.flashplay.connect == 3) {
        controller.wireless_ready = 1;
        controller.peer_state = 1;
        task_post(catalog.bt_main_name, BT_LE_CONNECTED, 0, NULL);
    }
    controller.host->state = HOST_ACTIVE;
}

static void le_event(const void *event)
{
    enum { CONNECTED = 1, UPDATE_COMPLETE = 3, LONG_TERM_KEY_REQUEST = 5 };
    const HciLeMeta *meta = event;
    switch (meta->subevent) {
        case CONNECTED:
            le_connected(event);
            break;
        case UPDATE_COMPLETE: {
            const HciLeStatus *update = event;
            le_hold_connection(bt_load16(update->handle));
            break;
        }
        case LONG_TERM_KEY_REQUEST: {
            const uint8_t *key = controller.local_key;
            controller.host->state = HOST_ACTIVE;
            hci_command(&catalog.hci_commands[LE_LONG_TERM_KEY_REPLY], controller.le_handle.value,
                        key);
            if (__builtin_expect(controller.flashplay.connect == 1, 1))
                distribute_keys();
            break;
        }
    }
}

static void host_event(const void *event)
{
    enum { ACL_LINK = 1 };
    const HciEventHeader *header = event;
    const uint8_t *peer = controller.peer_address;
    switch (header->code) {
        case CONNECTION_COMPLETE:
            connection_complete(event);
            break;
        case CONNECTION_REQUEST: {
            const HciConnectionRequest *request = event;
            if (request->type == ACL_LINK) {
                controller.connect_delay = 0;
                HCI_STORE_PEER(request->address);
                hci_command(&catalog.hci_commands[ACCEPT_CONNECTION], peer, 1);
            }
            break;
        }
        case DISCONNECTION_COMPLETE:
            disconnected(event);
            break;
        case AUTHENTICATION_COMPLETE: {
            const HciLinkStatus *authentication = event;
            if (authentication->status)
                hci_command(&catalog.hci_commands[LINK_KEY_NEGATIVE_REPLY], peer);
            else
                hci_command(&catalog.hci_commands[SET_CONNECTION_ENCRYPTION],
                            controller.connection_handle, 1);
            break;
        }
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
            hci_command(&catalog.hci_commands[PIN_CODE_REPLY], peer,
                        sizeof catalog.literals.pin_reply.pin,
                        (const uint8_t *)&catalog.literals.pin_reply);
            break;
        case KEY_REQUEST: {
            const uint8_t *key = controller.link_key;
            hci_command(&catalog.hci_commands[LINK_KEY_REPLY], peer, key);
            break;
        }
        case KEY_NOTIFICATION: {
            const HciKeyNotification *notification = event;
            memcpy(controller.link_key, notification->key, sizeof controller.link_key);
            controller.profile_dirty = 1;
            break;
        }
        case IO_CAPABILITY_REQUEST:
            hci_command(&catalog.hci_commands[IO_CAPABILITY_REPLY], peer, 3, 0, 4);
            break;
        case USER_CONFIRMATION_REQUEST:
            hci_command(&catalog.hci_commands[USER_CONFIRMATION_REPLY], peer);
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

/* Event and startup notifications carry only a type. Stop requests pass
 * a semaphore, while ACL delivery transfers the original packet. */
typedef union {
    uint32_t words[8];
    struct {
        uint32_t type;
        union {
            HostAcl acl;
            Semaphore *stop;
        };
    };
} HostInbox;

_Static_assert(sizeof(HostInbox) == 32 && offsetof(HostInbox, acl) == 4 &&
                   offsetof(HostInbox, stop) == 4,
               "H4 task inbox");

void host_task(void)
{
    HostInbox message;
    for (;;) {
        if (task_wait(message.words) != MESSAGE_RECEIVED)
            continue;
        switch (message.type) {
            case HOST_START: {
                channels_reset();
                if (controller.host_ready) {
                    controller.host->state = HOST_INITIALIZING;
                    controller.host->command = 0;
                    host_initialize();
                } else {
                    HciHost *host = new_host();
                    host->state = HOST_INITIALIZING;
                    host->command = 0;
                    host_initialize();
                    controller.host_ready = 1;
                }
                break;
            }
            case HOST_ACL: {
                uint8_t *packet = message.acl.packet;
                /* Keep the pool owner from the two handle octets on receipt.
                 * The dispatcher samples the low byte again. */
                unsigned low = packet[0];
                unsigned high = packet[1];
                host_acl(packet, message.acl.length);
                unsigned handle = (low | high << 8) & HANDLE_MASK;
                if (handle >= FIRST_LE_HANDLE)
                    le_release_acl(packet);
                else
                    classic_release_acl(packet);
                break;
            }
            case HOST_EVENT: {
                uint8_t *packet = buffer_pop(controller.host->events);
                host_event(packet + 1);
                buffer_release(packet);
                break;
            }
            case HOST_STOP:
                semaphore_post(message.stop);
                task_delay(10000);
                break;
        }
    }
}
