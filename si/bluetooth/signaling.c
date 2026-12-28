#include "bluetooth/signaling.h"
#include "base/state.h"
#include "bluetooth/acl_reply.h"
#include "bluetooth/bytes.h"
#include "bluetooth/channels.h"
#include "bluetooth/classic_session.h"
#include "bluetooth/classic_templates.h"
#include "bluetooth/commands.h"
#include "bluetooth/hci.h"
#include "bluetooth/host.h"
#include "kernel/message.h"
#include "kernel/task_config.h"
#include "system/bluetooth_events.h"
#include "system/cable.h"
#include "system/connection.h"
#include "system/flags.h"
#include "system/mode_state.h"
#include "system/pacing.h"
#include "system/peers.h"
#include <string.h>

MODULE_STATE uint16_t source_channel;

enum { EXTENDED_FEATURES = 2, FIXED_CHANNELS = 3 };

static inline void prepare_signal(SignalPacket *reply, const uint8_t *form, unsigned size)
{
    uint8_t *bytes = (uint8_t *)reply;
    for (unsigned i = 0; i < size; ++i)
        bytes[i] = form[i];
}

static inline void signal_header(SignalPacket *reply, uint8_t handle, uint8_t identifier)
{
    reply->handle = handle;
    reply->channel[0] = SIGNALING_CHANNEL;
    reply->channel[1] = 0;
    reply->identifier = identifier;
}

static inline void send_signal(const SignalPacket *reply, unsigned size)
{
    hci_send_acl((const uint8_t *)reply + 1, size - 1);
    pacing_set_sent(pacing_state()->sent + 1);
}

static inline const void *remote_channel(unsigned service)
{
    switch (service) {
        case PSM_SDP:
            return &classic_session.channels.remote_sdp;
        case PSM_RFCOMM:
            return rfcomm_channel;
        case PSM_HID_CONTROL:
            return &classic_session.channels.remote_control;
        case PSM_HID_INTERRUPT:
            return &classic_session.channels.remote_interrupt;
        default:
            return NULL;
    }
}

static void incoming_channel(uint8_t *packet, SignalPacket *reply)
{
    Channels *channels = &classic_session.channels;
    uint16_t local = channels->last + 1;
    if (local > UINT8_MAX)
        local = 0x44;
    channels->last = local;
    packet[8] = 0;
    unsigned service = classic_session.channel_argument;
    switch (service) {
        case PSM_HID_INTERRUPT:
            if (connection_state()->incoming == 1) {
                hci_command(&hci_commands[WRITE_SCAN_ENABLE], 0);
                local = channels->last;
            }
            /* The source CID is still in the packet during the scan command. */
            bt_copy16(&channels->remote_interrupt, packet + 14);
            classic_session.channel_service = PSM_HID_INTERRUPT;
            channels->local_interrupt = local;
            break;
        case PSM_HID_CONTROL:
            bt_copy16(&channels->remote_control, packet + 14);
            classic_session.channel_service = PSM_HID_CONTROL;
            channels->local_control = local;
            if (connection_state()->incoming != 1)
                connection_set_incoming(1);
            break;
        case PSM_SDP:
            classic_session.channel_service = PSM_SDP;
            bt_copy16(&channels->remote_sdp, packet + 14);
            channels->local_sdp = local;
            break;
        default:
            service = classic_session.channel_service;
            break;
    }

    prepare_signal(reply, connect_response, sizeof connect_response);
    signal_header(reply, connection_state()->handle, classic_session.request_id);
    const void *remote = remote_channel(service);
    if (remote)
        copy_channel(reply->value + 2, remote);
    /* Retain the allocated low byte. The high byte is sampled again
     * when the reply is assembled, after both remote CID octets. */
    reply->value[0] = local;
    reply->value[1] = ((const uint8_t *)&channels->last)[1];
    send_signal(reply, sizeof connect_response);
    task_delay(1);
    channels_configure(classic_session.channel_service);
}

static void outgoing_channel(uint8_t result, const uint8_t destination[2])
{
    if (result) {
        connection_set_retry_phase(RETRY_WAIT);
        connection_set_retry_ticks(5);
        return;
    }
    link_flags_clear(PEER_CONNECTING);
    Channels *channels = &classic_session.channels;
    unsigned service = classic_session.channel_service;
    uint16_t *local;
    uint8_t *low, *high;
    switch (service) {
        case PSM_HID_CONTROL:
            local = &channels->local_control;
            low = (uint8_t *)&channels->remote_control;
            high = low + 1;
            break;
        case PSM_SDP:
            local = &channels->local_sdp;
            low = (uint8_t *)&channels->remote_sdp;
            high = low + 1;
            break;
        case PSM_HID_INTERRUPT:
            local = &channels->local_interrupt;
            low = (uint8_t *)&channels->remote_interrupt;
            high = low + 1;
            break;
        default:
            goto configure;
    }
    /* Publish both peer bytes before sampling the current local CID. */
    *low = destination[0];
    *high = destination[1];
    *local = channels->last;
configure:
    channels_configure(service);
}

static void configuration_complete(void)
{
    if (connection_state()->incoming != 1 && classic_session.channel_service == PSM_HID_CONTROL) {
        classic_session.channel_service = PSM_HID_INTERRUPT;
        channels_connect(PSM_HID_INTERRUPT);
        connection_set_control_ready(1);
    }
    if (classic_session.channel_argument == classic_session.channels.local_control) {
        connection_set_control_ready(1);
        return;
    }
    if (classic_session.channel_argument != classic_session.channels.local_interrupt ||
        connection_state()->control_ready != 1)
        return;

    if (connection_state()->incoming == 1 && !(peers_state()->dirty & 1)) {
        peers_set_dirty(1);
        uint8_t unknown[sizeof peers_state()->link_key];
        memset(unknown, 1, sizeof unknown);
        peers_set_link_key(unknown);
    }
    connection_set_control_ready(2);
    connection_set_wireless_ready(1);
    connection_set_hid_ready(1);
    connection_set_incoming(0);
    connection_set_retry_phase(0);
    connection_set_retry_ticks(0);
    /* The USB interrupt can change ownership between these two checks. */
    if (link_flags_test(VENDOR_SESSION) && link_flags_test(USB_HOST)) {
        link_flags_clear(USB_HOST);
        bluetooth_release_usb();
    }
}

static void disconnect_channel(const uint8_t *source, ClassicRequest request, SignalPacket *reply)
{
    classic_session.request_id = request.identifier;
    uint8_t *remote_bytes = (uint8_t *)&source_channel;
    uint8_t low = source[0];
    remote_bytes[0] = low;
    uint8_t high = source[1];
    remote_bytes[1] = high;
    prepare_signal(reply, disconnect_response, sizeof disconnect_response);
    signal_header(reply, request.handle, request.identifier);
    copy_channel(reply->value, request.argument);
    reply->value[2] = low;
    reply->value[3] = high;
    send_signal(reply, sizeof disconnect_response);

    /* The completion path uses the current channel, even if the
     * transport changed the request state while sending the reply. */
    uint16_t remote = source_channel;
    if (remote == classic_session.channels.remote_control) {
        bluetooth_disconnect();
        uint8_t state = cable_state()->linked;
        uint32_t flags = link_flags();
        if (state) {
            if (flags & USB_HOST) {
                mode_state_set_pending(IDLE_MODE);
                task_post(bt_main_name, BT_CABLE, 0, NULL);
            }
        } else {
            connection_set_hid_ready(0);
            connection_set_disconnect_pending(0);
            connection_set_wireless_ready(0);
            if (flags & SWITCH_PAGE) {
                link_flags_set(RETRY_DISCONNECT);
                connection_set_retry_action(RETRY_CONNECT);
                connection_set_retry_delay(10);
            } else
                connection_set_wired_requested(1);
        }
    } else if (remote == classic_session.channels.remote_sdp && connection_state()->incoming != 1) {
        channels_restart(&classic_session.channels);
        classic_session.channel_service = PSM_HID_CONTROL;
        channels_connect(PSM_HID_CONTROL);
    }
}

static void information(ClassicRequest request, SignalPacket *reply)
{
    if (request.argument[0] == FIXED_CHANNELS) {
        unsigned size = sizeof fixed_response;
        prepare_signal(reply, fixed_response, size);
        signal_header(reply, request.handle, request.identifier);
        send_signal(reply, size);
    } else if (request.argument[0] == EXTENDED_FEATURES) {
        unsigned size = sizeof feature_response;
        prepare_signal(reply, feature_response, size);
        signal_header(reply, request.handle, request.identifier);
        send_signal(reply, size);
    }
}

void channels_signal(uint8_t *packet, ClassicRequest request, SignalPacket *reply)
{
    classic_session.request_id = request.identifier;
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
            /* Configuration is addressed to a local CID. A reused HID
             * control CID wins over the old interrupt binding. */
            uint16_t local = classic_session.channel_argument;
            unsigned service = PSM_SDP;
            if (local == classic_session.channels.local_control)
                service = PSM_HID_CONTROL;
            else if (local == classic_session.channels.local_interrupt)
                service = PSM_HID_INTERRUPT;
            prepare_signal(reply, configure_response, sizeof configure_response);
            signal_header(reply, request.handle, request.identifier);
            copy_channel(reply->value, remote_channel(service));
            send_signal(reply, sizeof configure_response);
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
            classic_session.request_id = request.identifier;
            break;
        case SIGNAL_INFORMATION_REQUEST:
            if (packet[10] >= 2)
                information(request, reply);
            break;
    }
}
