#include "btstack/channels.h"
#include "base/state.h"
#include "btstack/acl_reply.h"
#include "btstack/classic_session.h"
#include "btstack/classic_templates.h"
#include "btstack/bluetooth.h"
#include "btstack/host.h"
#include "btstack/host_state.h"
#include "system/connection.h"
#include "system/pacing.h"

ClassicSession classic_session;
MODULE_STATE uint8_t signal_id;

enum { HOST_MTU = 800, NO_HANDLE = 0x30 };

void channels_open_hid(void)
{
    channels_restart(&classic_session.channels);
    classic_session.channel_service = PSM_HID_CONTROL;
    channels_connect(PSM_HID_CONTROL);
}

void channels_reset(void)
{
    connection_set_disconnect_pending(0);
    connection_set_hid_ready(0);
    classic_session.channels = (Channels){.last = FIRST_DYNAMIC_CID - 1};
    connection_set_handle(NO_HANDLE);
    signal_id = 0;
    pacing_set_completed(0);
    pacing_set_sent(0);
    host_state.control = 0;
    connection_set_interrupt_state(0);
}

typedef struct {
    uint8_t type, handle, flags, acl_size[2], length[2], channel[2];
    uint8_t code, identifier, size[2], service[2], source[2];
} ConnectionRequest;

_Static_assert(sizeof(ConnectionRequest) == 17 && offsetof(ConnectionRequest, handle) == 1 &&
                   offsetof(ConnectionRequest, identifier) == 10 &&
                   offsetof(ConnectionRequest, service) == 13 &&
                   offsetof(ConnectionRequest, source) == 15,
               "L2CAP connection request");

static const ConnectionRequest connection_request = {.type = HCI_ACL_DATA_PACKET,
                                                     .handle = 0x32,
                                                     .flags = HCI_ACL_FIRST,
                                                     .acl_size = {12},
                                                     .length = {8},
                                                     .channel = {SIGNALING_CHANNEL},
                                                     .code = SIGNAL_CONNECTION_REQUEST,
                                                     .identifier = 2,
                                                     .size = {4},
                                                     .service = {PSM_HID_CONTROL},
                                                     .source = {FIRST_DYNAMIC_CID}};

void channels_connect(unsigned service)
{
    uint16_t cid = classic_session.channels.last + 1;
    if (cid > UINT8_MAX)
        cid = RESTART_CID;
    classic_session.channels.last = cid;

    unsigned i;
    uint8_t packet[CLASSIC_REPLY_CAPACITY];
    enum {
        HANDLE = offsetof(ConnectionRequest, handle),
        IDENTIFIER = offsetof(ConnectionRequest, identifier),
        PSM = offsetof(ConnectionRequest, service),
        SOURCE = offsetof(ConnectionRequest, source),
    };

    uint8_t identifier = ++signal_id;
    packet[IDENTIFIER] = identifier;
    for (i = 0; i < sizeof connection_request; ++i)
        packet[i] = ((const uint8_t *)&connection_request)[i];
    uint8_t handle = connection_state()->handle;
    packet[IDENTIFIER] = identifier;
    packet[HANDLE] = handle;

    /* For any other service the request stays one for HID control. */
    if (service == PSM_HID_INTERRUPT || service == PSM_SDP) {
        packet[PSM] = service;
        packet[PSM + 1] = 0;
    } else if (service == PSM_HID_CONTROL) {
        packet[PSM] = PSM_HID_CONTROL;
        packet[PSM + 1] = 0;
    }

    const uint8_t *source = (const uint8_t *)&cid;
    packet[SOURCE] = source[0];
    packet[SOURCE + 1] = source[1];
    hci_send_acl(packet + HANDLE, sizeof(ConnectionRequest) - HANDLE);
    pacing_set_sent(pacing_state()->sent + 1);
}

const uint8_t *channels_remote(unsigned service)
{
    const Channels *channels = &classic_session.channels;
    switch (service) {
        case PSM_SDP:
            return (const uint8_t *)&channels->remote_sdp;
        case PSM_RFCOMM:
            return rfcomm_channel;
        case PSM_HID_CONTROL:
            return (const uint8_t *)&channels->remote_control;
        case PSM_HID_INTERRUPT:
            return (const uint8_t *)&channels->remote_interrupt;
        default:
            return NULL;
    }
}

static void put_word(uint8_t *field, unsigned value)
{
    field[0] = value;
    field[1] = value >> 8;
}

void channels_configure(unsigned service)
{
    uint8_t packet[CLASSIC_REPLY_CAPACITY];
    for (unsigned i = 0; i < sizeof configure_request; i++)
        packet[i] = configure_request[i];
    packet[offsetof(SignalPacket, handle)] = connection_state()->handle;
    packet[offsetof(SignalPacket, channel)] = SIGNALING_CHANNEL;
    packet[offsetof(SignalPacket, channel) + 1] = 0;
    packet[offsetof(SignalPacket, identifier)] = ++signal_id;
    const uint8_t *remote = channels_remote(service);
    if (remote)
        copy_channel(packet + offsetof(SignalPacket, configure.destination), remote);
    put_word(packet + offsetof(SignalPacket, configure.mtu), HOST_MTU);
    hci_send_acl(packet + 1, sizeof configure_request - 1);
    pacing_set_sent(pacing_state()->sent + 1);
}
