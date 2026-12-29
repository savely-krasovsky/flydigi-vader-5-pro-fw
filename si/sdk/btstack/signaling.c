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
    enum { REFUSED_RETRY_TICKS = 5 };
    if (result) {
        connection_set_retry_phase(RETRY_WAIT);
        connection_set_retry_ticks(REFUSED_RETRY_TICKS);
        return;
    }
    link_flags_clear(PEER_CONNECTING);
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

    if (connection_state()->incoming == 1 && !(peers_state()->dirty & 1)) {
        peers_set_dirty(1);
        uint8_t unknown[sizeof peers_state()->link_key];
        memset(unknown, NO_LINK_KEY, sizeof unknown);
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

/* The host has closed the HID control channel, and with it the connection. */
static void control_closed(void)
{
    enum { RETRY_DELAY_TICKS = 10 };
    bluetooth_disconnect();
    uint8_t linked = cable_state()->linked;
    uint32_t flags = link_flags();
    if (linked) {
        if (flags & USB_HOST) {
            mode_state_set_pending(IDLE_MODE);
            task_post(bt_main_name, BT_CABLE, 0, NULL);
        }
        return;
    }
    connection_set_hid_ready(0);
    connection_set_disconnect_pending(0);
    connection_set_wireless_ready(0);
    if (flags & SWITCH_PAGE) {
        link_flags_set(RETRY_DISCONNECT);
        connection_set_retry_action(RETRY_CONNECT);
        connection_set_retry_delay(RETRY_DELAY_TICKS);
    } else {
        connection_set_wired_requested(1);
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

    uint16_t remote = source_channel;
    if (remote == classic_session.channels.remote_control) {
        control_closed();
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
