#include "bluetooth/channels.h"
#include "bluetooth/acl_reply.h"
#include "reconstruction/catalog.h"
#include "bluetooth/hci.h"
#include "reconstruction/ram.h"

enum {
    FIRST_DYNAMIC_CID = 0x40,
    HOST_MTU = 800,
};

void channels_reset(void)
{
    controller.disconnect_pending = 0;
    controller.hid_ready = 0;
    controller.channels = (Channels){.last = FIRST_DYNAMIC_CID - 1};
    controller.connection_handle = 0x30;
    controller.signal_id = 0;
    controller.acl_completed = 0;
    controller.acl_sent = 0;
    controller.control_state = 0;
    controller.interrupt_state = 0;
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

static const ConnectionRequest connection_request = {.type = HCI_ACL,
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
    uint16_t cid = controller.channels.last + 1;
    if (cid > UINT8_MAX)
        cid = FIRST_DYNAMIC_CID + 4;
    controller.channels.last = cid;

    /* Connect and Configure each stage a complete H4 signaling packet
     * in a 100-byte workspace. The transport supplies the type byte. */
    unsigned i;
    uint8_t packet[CLASSIC_REPLY_CAPACITY];
    enum {
        HANDLE = offsetof(ConnectionRequest, handle),
        IDENTIFIER = offsetof(ConnectionRequest, identifier),
        PSM = offsetof(ConnectionRequest, service),
        SOURCE = offsetof(ConnectionRequest, source),
    };

    /* The host writes the new identifier before copying the template,
     * then restores it over the template's identifier. */
    uint8_t identifier = ++controller.signal_id;
    packet[IDENTIFIER] = identifier;
    for (i = 0; i < sizeof connection_request; ++i)
        packet[i] = ((const uint8_t *)&connection_request)[i];
    uint8_t handle = controller.connection_handle;
    packet[IDENTIFIER] = identifier;
    packet[HANDLE] = handle;

    /* Other PSMs leave the template's HID control service in place. */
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
    controller.acl_sent++;
}

static void put_word(uint8_t *field, unsigned value)
{
    field[0] = value;
    field[1] = value >> 8;
}

void channels_configure(unsigned service)
{
    uint8_t packet[CLASSIC_REPLY_CAPACITY];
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
