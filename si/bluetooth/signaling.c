#include "bluetooth/channels.h"
#include "reconstruction/catalog.h"
#include "bluetooth/bytes.h"
#include "bluetooth/commands.h"
#include "bluetooth/hci.h"
#include "link/bluetooth.h"
#include "reconstruction/ram.h"
#include "system/message.h"
#include "system/task_config.h"
#include "usb/device.h"
#include <string.h>

enum {
    CONNECTION_REQUEST = 2,
    CONNECTION_RESPONSE,
    CONFIGURE_REQUEST,
    CONFIGURE_RESPONSE,
    DISCONNECT_REQUEST,
    DISCONNECT_RESPONSE,
    ECHO_REQUEST,
    INFORMATION_REQUEST = 10,
    INFORMATION_RESPONSE
};
enum { PSM_RFCOMM = 3, EXTENDED_FEATURES = 2, FIXED_CHANNELS = 3 };
enum { HOST_MTU = 800 };

typedef struct {
    uint8_t type, handle, flags, acl_size[2], length[2], channel[2];
    uint8_t code, identifier, size[2];
    union {
        uint8_t value[12];
        struct {
            uint8_t destination[2], flags[2], type, length, mtu[2];
        } configure;
    };
} SignalPacket;

_Static_assert(sizeof(SignalPacket) == 25 && offsetof(SignalPacket, value) == 13 &&
                   offsetof(SignalPacket, configure.mtu) == 19,
               "H4 signaling packet");

#define SIGNAL(code, id, size)                                                                     \
    HCI_ACL, 0x32, HCI_ACL_FIRST, (size) + 8, 0, (size) + 4, 0, 1, 0, code, id, size, 0
/* RFCOMM has no negotiated CID. The host reads a zero word from
 * the same table as the configuration request. */
const uint8_t rfcomm_channel[2] = {0, 0};
const uint8_t configure_request[] = {SIGNAL(CONFIGURE_REQUEST, 1, 8), 64, 0, 0, 0, 1, 2, 48, 0};
static const uint8_t connect_response[] = {
    SIGNAL(CONNECTION_RESPONSE, 1, 8), 64, 0, 65, 0, 0, 0, 0, 0};
static const uint8_t feature_response[] = {
    SIGNAL(INFORMATION_RESPONSE, 2, 8), 2, 0, 0, 0, 0x80, 2, 0, 0};
static const uint8_t configure_response[] = {
    SIGNAL(CONFIGURE_RESPONSE, 1, 10), 64, 0, 0, 0, 0, 0, 1, 2, 0xa0, 2};
static const uint8_t fixed_response[] = {
    SIGNAL(INFORMATION_RESPONSE, 2, 12), 3, 0, 0, 0, 6, 0, 0, 0, 0, 0, 0, 0};
static const uint8_t disconnect_response[] = {SIGNAL(DISCONNECT_RESPONSE, 1, 4), 71, 0, 70, 0};

static void put_word(uint8_t *field, unsigned value)
{
    field[0] = value;
    field[1] = value >> 8;
}

static void prepare_signal(SignalPacket *packet, const uint8_t *form, unsigned length,
                           uint8_t handle, uint8_t identifier)
{
    memcpy(packet, form, length);
    packet->handle = handle;
    packet->identifier = identifier;
}

static void send_signal(const SignalPacket *packet)
{
    hci_send_acl((const uint8_t *)packet + 1, packet->acl_size[0] + 4);
    controller.acl_sent++;
}

static const void *remote_channel(unsigned service)
{
    switch (service) {
        case PSM_SDP:
            return &controller.channels.remote_sdp;
        case PSM_RFCOMM:
            return catalog.rfcomm_channel;
        case PSM_HID_CONTROL:
            return &controller.channels.remote_control;
        case PSM_HID_INTERRUPT:
            return &controller.channels.remote_interrupt;
        default:
            return NULL;
    }
}

static inline void copy_channel(uint8_t destination[2], const void *channel)
{
    const uint8_t *bytes = channel;
    destination[0] = bytes[0];
    destination[1] = bytes[1];
}

void channels_configure(unsigned service)
{
    uint8_t packet[100];
    for (unsigned i = 0; i < sizeof catalog.configure_request; i++)
        packet[i] = catalog.configure_request[i];
    packet[offsetof(SignalPacket, handle)] = controller.connection_handle;
    packet[offsetof(SignalPacket, channel)] = 1;
    packet[offsetof(SignalPacket, channel) + 1] = 0;
    packet[offsetof(SignalPacket, identifier)] = ++controller.signal_id;
    enum { DESTINATION = offsetof(SignalPacket, configure.destination) };
    switch (service) {
        case PSM_HID_INTERRUPT:
            copy_channel(packet + DESTINATION, &controller.channels.remote_interrupt);
            break;
        case PSM_HID_CONTROL:
            copy_channel(packet + DESTINATION, &controller.channels.remote_control);
            break;
        case PSM_RFCOMM:
            copy_channel(packet + DESTINATION, catalog.rfcomm_channel);
            break;
        case PSM_SDP:
            copy_channel(packet + DESTINATION, &controller.channels.remote_sdp);
            break;
    }
    put_word(packet + offsetof(SignalPacket, configure.mtu), HOST_MTU);
    hci_send_acl(packet + 1, sizeof catalog.configure_request - 1);
    controller.acl_sent++;
}

static void incoming_channel(uint8_t *packet)
{
    Channels *channels = &controller.channels;
    uint16_t local = channels->last + 1;
    if (local > UINT8_MAX)
        local = 0x44;
    channels->last = local;
    packet[8] = 0;
    unsigned service = controller.channel_argument;
    switch (service) {
        case PSM_SDP:
            controller.channel_service = PSM_SDP;
            bt_copy16(&channels->remote_sdp, packet + 14);
            channels->local_sdp = local;
            break;
        case PSM_HID_CONTROL:
            bt_copy16(&channels->remote_control, packet + 14);
            controller.channel_service = PSM_HID_CONTROL;
            channels->local_control = local;
            if (controller.incoming_link != 1)
                controller.incoming_link = 1;
            break;
        case PSM_HID_INTERRUPT:
            if (controller.incoming_link == 1) {
                hci_command(&hci_commands[WRITE_SCAN_ENABLE], 0);
                local = channels->last;
            }
            /* The source CID is still in the packet during the scan command. */
            bt_copy16(&channels->remote_interrupt, packet + 14);
            controller.channel_service = PSM_HID_INTERRUPT;
            channels->local_interrupt = local;
            break;
        default:
            service = controller.channel_service;
            break;
    }

    SignalPacket reply;
    prepare_signal(&reply, connect_response, sizeof connect_response, controller.connection_handle,
                   controller.request_id);
    const void *remote = remote_channel(service);
    if (remote)
        copy_channel(reply.value + 2, remote);
    /* Retain the allocated low byte. The high byte is sampled again
     * when the reply is assembled, after both remote CID octets. */
    reply.value[0] = local;
    reply.value[1] = ((const uint8_t *)&channels->last)[1];
    send_signal(&reply);
    task_delay(1);
    channels_configure(controller.channel_service);
}

static void outgoing_channel(uint8_t result, const uint8_t destination[2])
{
    if (result) {
        controller.retry_phase = RETRY_WAIT;
        controller.retry_ticks = 5;
        return;
    }
    controller.flags &= ~PEER_CONNECTING;
    Channels *channels = &controller.channels;
    unsigned service = controller.channel_service;
    switch (service) {
        case PSM_SDP:
            bt_copy16(&channels->remote_sdp, destination);
            channels->local_sdp = channels->last;
            break;
        case PSM_HID_CONTROL:
            bt_copy16(&channels->remote_control, destination);
            channels->local_control = channels->last;
            break;
        case PSM_HID_INTERRUPT:
            bt_copy16(&channels->remote_interrupt, destination);
            channels->local_interrupt = channels->last;
            break;
    }
    channels_configure(service);
}

static void configuration_complete(void)
{
    if (controller.incoming_link != 1 && controller.channel_service == PSM_HID_CONTROL) {
        controller.channel_service = PSM_HID_INTERRUPT;
        channels_connect(PSM_HID_INTERRUPT);
        controller.control_ready = 1;
    }
    if (controller.channel_argument == controller.channels.local_control) {
        controller.control_ready = 1;
        return;
    }
    if (controller.channel_argument != controller.channels.local_interrupt ||
        controller.control_ready != 1)
        return;

    if (controller.incoming_link == 1 && !(controller.profile_dirty & 1)) {
        controller.profile_dirty = 1;
        for (unsigned i = 0; i < sizeof controller.link_key; ++i)
            controller.link_key[i] = 1;
    }
    controller.control_ready = 2;
    controller.wireless_ready = 1;
    controller.hid_ready = 1;
    controller.incoming_link = 0;
    controller.retry_phase = 0;
    controller.retry_ticks = 0;
    /* The USB interrupt can change ownership between these two checks. */
    volatile uint32_t *flags = &controller.flags;
    if ((*flags & VENDOR_SESSION) && (*flags & USB_HOST)) {
        *flags &= ~USB_HOST;
        usb_disable();
    }
}

static void disconnect_channel(const uint8_t *source, ClassicRequest request)
{
    controller.request_id = request.identifier;
    uint8_t *remote_bytes = (uint8_t *)&controller.source_channel;
    uint8_t low = source[0];
    remote_bytes[0] = low;
    uint8_t high = source[1];
    remote_bytes[1] = high;
    SignalPacket reply;
    prepare_signal(&reply, disconnect_response, sizeof disconnect_response, request.handle,
                   request.identifier);
    copy_channel(reply.value, request.argument);
    reply.value[2] = low;
    reply.value[3] = high;
    send_signal(&reply);

    /* The completion path uses the current channel, even if the
     * transport changed the request state while sending the reply. */
    uint16_t remote = controller.source_channel;
    if (remote == controller.channels.remote_control) {
        bluetooth_disconnect();
        volatile Controller *pad = &controller;
        uint8_t state = pad->link_state;
        uint32_t flags = pad->flags;
        if (state) {
            if (flags & USB_HOST) {
                controller.pending_mode = IDLE_MODE;
                task_post(bt_main_name, BT_CABLE, 0, NULL);
            }
        } else {
            controller.hid_ready = 0;
            controller.disconnect_pending = 0;
            controller.wireless_ready = 0;
            if (flags & SWITCH_PAGE) {
                pad->flags |= RETRY_DISCONNECT;
                pad->retry_action = RETRY_CONNECT;
                pad->retry_delay = 10;
            } else
                controller.wired_requested = 1;
        }
    } else if (remote == controller.channels.remote_sdp && controller.incoming_link != 1) {
        controller.channels.last = 0x3f;
        controller.channel_service = PSM_HID_CONTROL;
        channels_connect(PSM_HID_CONTROL);
    }
}

static void information(ClassicRequest request)
{
    uint8_t type = request.argument[0];
    SignalPacket reply;
    if (type == EXTENDED_FEATURES) {
        prepare_signal(&reply, feature_response, sizeof feature_response, request.handle,
                       request.identifier);
    } else if (type == FIXED_CHANNELS) {
        prepare_signal(&reply, fixed_response, sizeof fixed_response, request.handle,
                       request.identifier);
    } else
        return;
    send_signal(&reply);
}

void channels_signal(uint8_t *packet, ClassicRequest request)
{
    controller.request_id = request.identifier;
    switch (packet[8]) {
        case CONNECTION_REQUEST:
            incoming_channel(packet);
            break;
        case CONNECTION_RESPONSE:
            packet[8] = 0;
            outgoing_channel(packet[16], request.argument);
            break;
        case CONFIGURE_REQUEST: {
            packet[8] = 0;
            const uint16_t *remote =
                controller.channel_argument == controller.channels.local_control
                    ? &controller.channels.remote_control
                : controller.channel_argument == controller.channels.local_interrupt
                    ? &controller.channels.remote_interrupt
                    : &controller.channels.remote_sdp;
            SignalPacket reply;
            prepare_signal(&reply, configure_response, sizeof configure_response, request.handle,
                           request.identifier);
            copy_channel(reply.value, remote);
            send_signal(&reply);
            break;
        }
        case CONFIGURE_RESPONSE:
            packet[8] = 0;
            configuration_complete();
            break;
        case DISCONNECT_REQUEST:
            packet[8] = 0;
            disconnect_channel(packet + 14, request);
            break;
        case ECHO_REQUEST:
            controller.request_id = request.identifier;
            break;
        case INFORMATION_REQUEST:
            if (packet[10] >= 2)
                information(request);
            break;
    }
}
