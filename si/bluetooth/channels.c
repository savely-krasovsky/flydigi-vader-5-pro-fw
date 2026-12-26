#include "bluetooth/channels.h"
#include "bluetooth/hci.h"
#include "reconstruction/ram.h"

enum {
    FIRST_DYNAMIC_CID = 0x40,
    SIGNALING_CID = 1,
    CONNECTION_REQUEST = 2,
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

_Static_assert(sizeof(ConnectionRequest) == 17 && offsetof(ConnectionRequest, service) == 13,
               "L2CAP connection request");

static const ConnectionRequest connection_request = {.type = HCI_ACL,
                                                     .handle = 0x32,
                                                     .flags = HCI_ACL_FIRST,
                                                     .acl_size = {12},
                                                     .length = {8},
                                                     .channel = {SIGNALING_CID},
                                                     .code = CONNECTION_REQUEST,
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
    controller.signal_id++;

    ConnectionRequest request = connection_request;
    request.handle = controller.connection_handle;
    request.identifier = controller.signal_id;
    if (service == PSM_SDP || service == PSM_HID_CONTROL || service == PSM_HID_INTERRUPT)
        request.service[0] = service;
    request.source[0] = cid;
    request.source[1] = cid >> 8;
    hci_send_acl((const uint8_t *)&request + 1, sizeof request - 1);
    controller.acl_sent++;
}
