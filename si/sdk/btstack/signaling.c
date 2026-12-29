#include "sdk/btstack/signaling.h"
#include "base/state.h"
#include "sdk/btstack/acl_reply.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btstack/channels.h"
#include "sdk/btstack/classic_session.h"
#include "sdk/btstack/classic_templates.h"
#include "include_lib/btstack/commands.h"
#include "include_lib/btstack/hci.h"
#include "include_lib/btstack/host.h"
#include "kernel/task.h"
#include "system/connection.h"
#include "system/pacing.h"

MODULE_STATE uint16_t source_channel;

/* What an information request asks for. */
enum { EXTENDED_FEATURES = 2, FIXED_CHANNELS = 3 };

/* Offsets in a received packet: the second and the third word of the value. */
enum { SOURCE_CID = RX_VALUE + 2, CONNECTION_RESULT = RX_VALUE + 4 };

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
    hci_send_acl((const uint8_t *)reply + H4_HANDLE, size - H4_HANDLE);
    pacing_set_sent(pacing_state()->sent + 1);
}

static void incoming_channel(uint8_t *packet, SignalPacket *reply)
{
    Channels *channels = &classic_session.channels;
    uint16_t local = channels->last + 1;
    if (local > UINT8_MAX)
        local = RESTART_CID;
    channels->last = local;
    packet[RX_CODE] = 0;
    unsigned service = classic_session.channel_argument;
    switch (service) {
        case PSM_HID_INTERRUPT:
            if (connection_state()->incoming == 1) {
                hci_command(&hci_commands[WRITE_SCAN_ENABLE], 0);
                local = channels->last;
            }
            bt_copy16(&channels->remote_interrupt, packet + SOURCE_CID);
            classic_session.channel_service = PSM_HID_INTERRUPT;
            channels->local_interrupt = local;
            break;
        case PSM_HID_CONTROL:
            bt_copy16(&channels->remote_control, packet + SOURCE_CID);
            classic_session.channel_service = PSM_HID_CONTROL;
            channels->local_control = local;
            if (connection_state()->incoming != 1)
                connection_set_incoming(1);
            break;
        case PSM_SDP:
            classic_session.channel_service = PSM_SDP;
            bt_copy16(&channels->remote_sdp, packet + SOURCE_CID);
            channels->local_sdp = local;
            break;
        default:
            service = classic_session.channel_service;
            break;
    }

    prepare_signal(reply, connect_response, sizeof connect_response);
    signal_header(reply, connection_state()->handle, classic_session.request_id);
    const uint8_t *remote = channels_remote(service);
    if (remote)
        copy_channel(reply->value + 2, remote);
    /* The high byte is that of the last CID now. It is always zero. */
    reply->value[0] = local;
    reply->value[1] = ((const uint8_t *)&channels->last)[1];
    send_signal(reply, sizeof connect_response);
    task_delay(1);
    channels_configure(classic_session.channel_service);
}

static void open_channel(uint16_t *remote, uint16_t *local, const uint8_t destination[2])
{
    copy_channel((uint8_t *)remote, destination);
    *local = classic_session.channels.last;
}

static void outgoing_channel(uint8_t result, const uint8_t destination[2])
{
    classic_channel_response(result);
    if (result)
        return;
    unsigned service = classic_session.channel_service;
    Channels *channels = &classic_session.channels;
    switch (service) {
        case PSM_HID_CONTROL:
            open_channel(&channels->remote_control, &channels->local_control, destination);
            break;
        case PSM_SDP:
            open_channel(&channels->remote_sdp, &channels->local_sdp, destination);
            break;
        case PSM_HID_INTERRUPT:
            open_channel(&channels->remote_interrupt, &channels->local_interrupt, destination);
            break;
        default:
            break;
    }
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

    classic_hid_ready();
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

    uint16_t remote = source_channel;
    if (remote == classic_session.channels.remote_control) {
        classic_control_closed();
    } else if (remote == classic_session.channels.remote_sdp && connection_state()->incoming != 1) {
        channels_open_hid();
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
    switch (packet[RX_CODE]) {
        case SIGNAL_CONNECTION_REQUEST:
            incoming_channel(packet, reply);
            break;
        case SIGNAL_CONNECTION_RESPONSE:
            packet[RX_CODE] = 0;
            outgoing_channel(packet[CONNECTION_RESULT], request.argument);
            break;
        case SIGNAL_CONFIGURE_REQUEST: {
            packet[RX_CODE] = 0;
            /* A CID that the control channel has taken over can still be that of the
             * interrupt channel. */
            uint16_t local = classic_session.channel_argument;
            unsigned service = PSM_SDP;
            if (local == classic_session.channels.local_control)
                service = PSM_HID_CONTROL;
            else if (local == classic_session.channels.local_interrupt)
                service = PSM_HID_INTERRUPT;
            prepare_signal(reply, configure_response, sizeof configure_response);
            signal_header(reply, request.handle, request.identifier);
            copy_channel(reply->value, channels_remote(service));
            send_signal(reply, sizeof configure_response);
            break;
        }
        case SIGNAL_CONFIGURE_RESPONSE:
            packet[RX_CODE] = 0;
            configuration_complete();
            break;
        case SIGNAL_DISCONNECT_REQUEST:
            packet[RX_CODE] = 0;
            disconnect_channel(packet + SOURCE_CID, request, reply);
            break;
        case SIGNAL_ECHO_REQUEST:
            classic_session.request_id = request.identifier;
            break;
        case SIGNAL_INFORMATION_REQUEST:
            if (packet[RX_SIGNAL_SIZE] >= sizeof request.argument)
                information(request, reply);
            break;
        default:
            break;
    }
}
