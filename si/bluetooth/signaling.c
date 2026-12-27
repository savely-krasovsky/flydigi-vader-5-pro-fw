#include "bluetooth/channels.h"
#include "bluetooth/acl_reply.h"
#include "reconstruction/catalog.h"
#include "bluetooth/bytes.h"
#include "bluetooth/commands.h"
#include "bluetooth/hci.h"
#include "link/bluetooth.h"
#include "reconstruction/ram.h"
#include "system/message.h"
#include "system/task_config.h"
#include "usb/device.h"

enum { PSM_RFCOMM = 3, EXTENDED_FEATURES = 2, FIXED_CHANNELS = 3 };
enum { HOST_MTU = 800 };

static void put_word(uint8_t *field, unsigned value)
{
    field[0] = value;
    field[1] = value >> 8;
}

static void prepare_signal(SignalPacket *reply, const uint8_t *form, unsigned size)
{
    uint8_t *bytes = (uint8_t *)reply;
    for (unsigned i = 0; i < size; ++i)
        bytes[i] = form[i];
}

static void signal_header(SignalPacket *reply, uint8_t handle, uint8_t identifier)
{
    reply->handle = handle;
    reply->channel[0] = SIGNALING_CHANNEL;
    reply->channel[1] = 0;
    reply->identifier = identifier;
}

static void send_signal(const SignalPacket *reply, unsigned size)
{
    hci_send_acl((const uint8_t *)reply + 1, size - 1);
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
    packet[offsetof(SignalPacket, channel)] = SIGNALING_CHANNEL;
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

static void incoming_channel(uint8_t *packet, SignalPacket *reply)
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

    prepare_signal(reply, catalog.connect_response, sizeof catalog.connect_response);
    signal_header(reply, controller.connection_handle, controller.request_id);
    const void *remote = remote_channel(service);
    if (remote)
        copy_channel(reply->value + 2, remote);
    /* Retain the allocated low byte. The high byte is sampled again
     * when the reply is assembled, after both remote CID octets. */
    reply->value[0] = local;
    reply->value[1] = ((const uint8_t *)&channels->last)[1];
    send_signal(reply, sizeof catalog.connect_response);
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

static void disconnect_channel(const uint8_t *source, ClassicRequest request, SignalPacket *reply)
{
    controller.request_id = request.identifier;
    uint8_t *remote_bytes = (uint8_t *)&controller.source_channel;
    uint8_t low = source[0];
    remote_bytes[0] = low;
    uint8_t high = source[1];
    remote_bytes[1] = high;
    prepare_signal(reply, catalog.disconnect_response, sizeof catalog.disconnect_response);
    signal_header(reply, request.handle, request.identifier);
    copy_channel(reply->value, request.argument);
    reply->value[2] = low;
    reply->value[3] = high;
    send_signal(reply, sizeof catalog.disconnect_response);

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

static void information(ClassicRequest request, SignalPacket *reply)
{
    unsigned size;
    if (request.argument[0] == EXTENDED_FEATURES) {
        size = sizeof catalog.feature_response;
        prepare_signal(reply, catalog.feature_response, size);
    } else if (request.argument[0] == FIXED_CHANNELS) {
        size = sizeof catalog.fixed_response;
        prepare_signal(reply, catalog.fixed_response, size);
    } else
        return;
    signal_header(reply, request.handle, request.identifier);
    send_signal(reply, size);
}

void channels_signal(uint8_t *packet, ClassicRequest request, SignalPacket *reply)
{
    controller.request_id = request.identifier;
    switch (packet[8]) {
        case SIGNAL_CONNECTION_REQUEST:
            incoming_channel(packet, reply);
            break;
        case SIGNAL_CONNECTION_RESPONSE:
            packet[8] = 0;
            outgoing_channel(packet[16], request.argument);
            break;
        case SIGNAL_CONFIGURE_REQUEST: {
            packet[8] = 0;
            const uint16_t *remote =
                controller.channel_argument == controller.channels.local_control
                    ? &controller.channels.remote_control
                : controller.channel_argument == controller.channels.local_interrupt
                    ? &controller.channels.remote_interrupt
                    : &controller.channels.remote_sdp;
            prepare_signal(reply, catalog.configure_response, sizeof catalog.configure_response);
            signal_header(reply, request.handle, request.identifier);
            copy_channel(reply->value, remote);
            send_signal(reply, sizeof catalog.configure_response);
            break;
        }
        case SIGNAL_CONFIGURE_RESPONSE:
            packet[8] = 0;
            configuration_complete();
            break;
        case SIGNAL_DISCONNECT_REQUEST:
            packet[8] = 0;
            disconnect_channel(packet + 14, request, reply);
            break;
        case SIGNAL_ECHO_REQUEST:
            controller.request_id = request.identifier;
            break;
        case SIGNAL_INFORMATION_REQUEST:
            if (packet[10] >= 2)
                information(request, reply);
            break;
    }
}
