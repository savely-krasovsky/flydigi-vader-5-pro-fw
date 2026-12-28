#include "bluetooth/host.h"
#include "kernel/heap.h"
#include "bluetooth/acl_receive.h"
#include "bluetooth/aes128.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/classic_session.h"
#include "bluetooth/commands.h"
#include "bluetooth/controller.h"
#include "bluetooth/host_acl.h"
#include "bluetooth/host_event.h"
#include "bluetooth/host_init.h"
#include "bluetooth/host_state.h"
#include "bluetooth/le_command.h"
#include "bluetooth/le_link.h"
#include "bluetooth/le_packet.h"
#include "bluetooth/le_session.h"
#include "bluetooth/smp_block.h"
#include "bluetooth/smp_packets.h"
#include "bluetooth/transport.h"
#include "kernel/fault.h"
#include "kernel/message.h"
#include "kernel/task.h"
#include "kernel/task_config.h"
#include "system/bluetooth_events.h"
#include "system/connection.h"
#include "system/flags.h"
#include "system/mode_state.h"
#include "system/pacing.h"
#include "system/peers.h"
#include <stdbool.h>
#include <string.h>

HostState host_state;

/* The command carries sixteen octets of PIN whatever its length is. The
 * controller reads only the first four. */
enum { PIN_LENGTH = 4 };
static const uint8_t pin_code[16] = "0000";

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
    /* Both helpers reject only null pointers. The local buffers make
     * the result available at the common comparison below. */
    if (aes128_init(&aes, block)) {
        memcpy(block, input, sizeof block);
        if (aes128_encrypt(hash, block, &aes))
            smp_reverse_block(hash);
    }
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
        const LePeer *peer = &peers_state()->le[i];
        uint8_t key[SMP_BLOCK_SIZE];
        for (unsigned j = 0; j < sizeof key; ++j)
            key[sizeof key - 1 - j] = peer->peer_key[j];
        uint8_t address[6];
        for (unsigned j = 0; j < sizeof address; ++j)
            address[j] = peers_state()->address[j];
        if (!address_matches(address, key))
            continue;

        FlashplayProfile *profile = flashplay_profile();
        for (unsigned j = 0; j < sizeof key; ++j)
            profile->peer_key[sizeof key - 1 - j] = key[j];
        for (unsigned j = 0; j < sizeof key; ++j)
            le_session.local_key[j] = peer->local_key[j];
        memcpy(profile->local_key, le_session.local_key, sizeof profile->local_key);
        memcpy(profile->identity_key, le_session.local_key, sizeof profile->identity_key);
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
        const uint8_t *handle = (const uint8_t *)&connection_state()->le_handle.value;             \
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
    FlashplayProfile *profile = flashplay_profile();
    /* The profile reader can observe the signature before the flags. */
    volatile FlashplayProfile *shared = profile;
    shared->signature = 0x55;
    shared->flags = 0xaa;
    memcpy(profile->local_key, le_session.local_key, sizeof profile->local_key);
    memcpy(profile->identity_key, le_session.local_key, sizeof profile->identity_key);
    peers_set_dirty(1);

    /* This peripheral uses the same local value in the two key PDUs.
     * The central identification has a zero EDIV and eight random octets. */
    uint8_t reply[SHORT_REPLY];
    SMP_LOAD_REPLY(reply, smp_encryption_reply);
    for (unsigned i = 0; i < sizeof le_session.local_key; ++i)
        reply[SMP_VALUE + i] = le_session.local_key[i];
    SMP_SEND_REPLY(reply, smp_encryption_reply);

    SMP_LOAD_REPLY(reply, smp_central_reply);
    reply[SMP_VALUE] = 0;
    reply[SMP_VALUE + 1] = 0;
    for (unsigned i = 0; i < 8; ++i)
        reply[SMP_VALUE + 2 + i] = le_session.local_key[i];
    SMP_SEND_REPLY(reply, smp_central_reply);

    SMP_LOAD_REPLY(reply, smp_identity_reply);
    for (unsigned i = 0; i < sizeof le_session.local_key; ++i)
        reply[SMP_VALUE + i] = le_session.local_key[i];
    SMP_SEND_REPLY(reply, smp_identity_reply);

    SMP_LOAD_REPLY(reply, smp_address_reply);
    reply[SMP_VALUE] = 0;
    for (unsigned i = 0; i < sizeof le_session.address; ++i)
        reply[SMP_VALUE + 1 + i] = le_session.address[i];
    SMP_SEND_REPLY(reply, smp_address_reply);
}

static void connection_complete(const HciConnectionComplete *event)
{
    connection_set_handle(event->link.handle[0]);
    if (event->link.status) {
        /* The user task counts down the retry delay while the host
         * publishes the retry action. Preserve the separate byte writes. */
        if (mode_state()->mode == MODE_SWITCH && link_flags_test(SWITCH_PAGE)) {
            bluetooth_disconnect();
            link_flags_set(RETRY_DISCONNECT);
            connection_set_retry_action(RETRY_PAGE);
            connection_set_retry_delay(10);
        }
        return;
    }

    connection_set_retry_phase(0);
    if (mode_state()->request != OUTGOING_CONNECTION) {
        if (mode_state()->mode == MODE_BLUETOOTH) {
            hci_command(&hci_commands[CHANGE_PACKET_TYPE], connection_state()->handle, 0x3318);
            hci_command(&hci_commands[WRITE_LINK_POLICY], connection_state()->handle, 5);
        }
        return;
    }

    task_delay(1);
    if ((peers_state()->link_key[0] == 1 && peers_state()->link_key[1] == 1) ||
        (event->address[4] == 0xaa && event->address[5] == 0x55)) {
        channels_restart(&classic_session.channels);
        classic_session.channel_service = PSM_HID_CONTROL;
        channels_connect(PSM_HID_CONTROL);

        return;
    }
    task_delay(6);
    if (mode_state()->mode == MODE_BLUETOOTH) {
        hci_command(&hci_commands[WRITE_LINK_POLICY], connection_state()->handle, 15);
        task_delay(2);
    }
    if (connection_state()->link_pending)
        hci_command(&hci_commands[REQUEST_AUTHENTICATION], connection_state()->handle);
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
    if (handle == connection_state()->le_handle.value) {
        connection_set_interrupt_state(0);
        host_state.control = 0;
        le_session.subscribed = 0;
        connection_set_peer(0);
        le_session.advertising_step = 0;
    } else {
        connection_set_hid_ready(0);
        connection_set_wireless_ready(0);
        /* The USB worker can sample a wired request while the user task
         * is still waiting for the wireless selection to clear. */
        unsigned reason = event->reason;
        if (reason == REMOTE_USER) {
            if (!link_flags_test(SWITCH_PAGE) && !link_flags_test(PEER_CONNECTING) &&
                !link_flags_test(USB_HOST))
                connection_set_wired_requested(1);
            connection_set_wireless_selected(0);
        } else {
            connection_set_wireless_selected(0);
            if (reason == REMOTE_POWER_OFF || reason == LOCAL_HOST || reason == TIMEOUT) {
                connection_set_wired_requested(1);
            } else if (reason == LMP_TIMEOUT) {
                connection_set_disconnect_pending(0);
                connection_set_wired_requested(1);
            }
        }
        if (link_flags_test(RETRY_DISCONNECT))
            connection_set_wired_requested(0);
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
    pacing_set_pending(1);
    pacing_set_delay(0);
    if (event->link.status != 0)
        return;
    if (event->mode == SNIFF) {
        report_flags_set(REPORT_SNIFF);
        if (mode_state()->mode == MODE_SWITCH) {
            uint16_t interval;
            bt_copy16(&interval, event->interval);
            pacing_set_interval(sniff_report_interval(interval));
        }
    } else if (event->mode == ACTIVE) {
        report_flags_clear(REPORT_SNIFF);
    }
}

static void completed_packets(const HciCompletedPackets *event)
{
    unsigned handle = event->handle[0] | event->handle[1] << 8;
    if (handle == connection_state()->le_handle.value) {
        if (pacing_state()->le_outstanding)
            pacing_set_le_outstanding(pacing_state()->le_outstanding - (event->count[0]));
    } else if (handle == connection_state()->handle) {
        pacing_set_completed(pacing_state()->completed + 1);
        if (pacing_state()->outstanding)
            pacing_set_outstanding(pacing_state()->outstanding - 1);
    }
}

static void encryption_changed(const HciLinkStatus *event)
{
    if (event->handle[0] != connection_state()->handle ||
        mode_state()->request != OUTGOING_CONNECTION)
        return;
    task_delay(10);
    channels_restart(&classic_session.channels);
    classic_session.channel_service = PSM_HID_CONTROL;
    channels_connect(PSM_HID_CONTROL);
    if ((mode_state()->mode == MODE_SWITCH || mode_state()->mode == MODE_BLUETOOTH) &&
        mode_state()->flags & CONNECT_REQUEST) {
        mode_state_set_flags(mode_state()->flags & ~CONNECT_REQUEST);
        connection_set_retry_phase(RETRY_WAIT);
        connection_set_retry_ticks(40);
    }
}

static void le_connected(const HciLeConnection *event)
{
    le_session.peer_address_type = event->address_type;
    peers_set_reversed_address(event->address);
    select_le_peer();
    connection_set_le_handle((LeHandle){bt_load16(event->link.handle) & HANDLE_MASK});
    task_delay(1);
    if (peers_state()->flashplay.connect == 3) {
        connection_set_wireless_ready(1);
        connection_set_peer(1);
        task_post(bt_main_name, BT_LE_CONNECTED, 0, NULL);
    }
    host_state.driver->state = HOST_ACTIVE;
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
            const uint8_t *key = le_session.local_key;
            host_state.driver->state = HOST_ACTIVE;
            hci_command(&hci_commands[LE_LONG_TERM_KEY_REPLY], connection_state()->le_handle.value,
                        key);
            if (peers_state()->flashplay.connect == 1)
                distribute_keys();
            break;
        }
    }
}

static void host_event(const void *event)
{
    enum { ACL_LINK = 1 };
    const HciEventHeader *header = event;
    const uint8_t *peer = peers_state()->address;
    switch (header->code) {
        case CONNECTION_COMPLETE:
            connection_complete(event);
            break;
        case CONNECTION_REQUEST: {
            const HciConnectionRequest *request = event;
            if (request->type == ACL_LINK) {
                connection_set_connect_delay(0);
                peers_set_reversed_address(request->address);
                hci_command(&hci_commands[ACCEPT_CONNECTION], peer, 1);
            }
            break;
        }
        case DISCONNECTION_COMPLETE:
            disconnected(event);
            break;
        case AUTHENTICATION_COMPLETE: {
            const HciLinkStatus *authentication = event;
            if (authentication->status)
                hci_command(&hci_commands[LINK_KEY_NEGATIVE_REPLY], peer);
            else
                hci_command(&hci_commands[SET_CONNECTION_ENCRYPTION], connection_state()->handle,
                            1);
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
            hci_command(&hci_commands[PIN_CODE_REPLY], peer, PIN_LENGTH, pin_code);
            break;
        case KEY_REQUEST: {
            const uint8_t *key = peers_state()->link_key;
            hci_command(&hci_commands[LINK_KEY_REPLY], peer, key);
            break;
        }
        case KEY_NOTIFICATION: {
            const HciKeyNotification *notification = event;
            peers_set_link_key(notification->key);
            peers_set_dirty(1);
            break;
        }
        case IO_CAPABILITY_REQUEST:
            hci_command(&hci_commands[IO_CAPABILITY_REPLY], peer, 3, 0, 4);
            break;
        case USER_CONFIRMATION_REQUEST:
            hci_command(&hci_commands[USER_CONFIRMATION_REPLY], peer);
            break;
        case LE_META:
            le_event(event);
            break;
    }

    /* Any event advances the startup sequence while it is active. */
    if (host_state.driver->state == HOST_INITIALIZING) {
        host_state.driver->command++;
        host_initialize();
    }
}

static HciHost *new_host(void)
{
    enum { ARENA_BYTES = 2048, EVENT_BYTES = 512 };
    HciHost *host = malloc(sizeof *host);
    host_state.driver = host;
    if (host) {
        memset(host, 0, sizeof *host);
        /* The active host may change while an arena or its buffer
         * pool is being initialized. Publish each result to its owner. */
        void *arena = malloc(ARENA_BYTES);
        host_state.driver->memory = arena;
        if (arena) {
            memset(arena, 0, ARENA_BYTES);
            BufferPool *events = buffer_init(host_state.driver->memory, EVENT_BYTES);
            host = host_state.driver;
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
        if (message.type == HOST_EVENT) {
            uint8_t *packet = buffer_pop(host_state.driver->events);
            host_event(packet + 1);
            buffer_release(packet);
            continue;
        }
        switch (message.type) {
            case HOST_START: {
                channels_reset();
                if (host_state.ready) {
                    host_state.driver->state = HOST_INITIALIZING;
                    host_state.driver->command = 0;
                    host_initialize();
                } else {
                    HciHost *host = new_host();
                    host->state = HOST_INITIALIZING;
                    host->command = 0;
                    host_initialize();
                    host_state.ready = 1;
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
            case HOST_STOP:
                semaphore_post(message.stop);
                task_delay(10000);
                break;
        }
    }
}

void host_reset(void)
{
    host_state.ready = 0;
    le_session.enabled = 1;
}
