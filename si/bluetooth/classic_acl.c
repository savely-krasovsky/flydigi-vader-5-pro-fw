#include "bluetooth/host.h"
#include "bluetooth/bytes.h"
#include "bluetooth/channels.h"
#include "bluetooth/hci.h"
#include "bluetooth/hid_input.h"
#include "bluetooth/services.h"
#include "link/board.h"
#include "reconstruction/ram.h"
#include "switch/request.h"
#include "switch/rumble.h"
#include "switch/subcommand.h"
#include <string.h>

enum { SERVICE_SEARCH = 2, SERVICE_ATTRIBUTE = 4, SEARCH_ATTRIBUTE = 6 };
enum { SIGNALING_CHANNEL = 1, HID_DATA_OUT = 0xa2, HID_GET_REPORT = 0x41, HID_SUSPEND = 0x15 };

/* Two record handles, HID followed by device identification. The
 * two-record reply advertises 17 parameter bytes and carries 13. */
#define RECORD(n)                                 0, 1, 0, n
#define SEARCH_HEADER(transaction, count, length) 3, 0, transaction, 0, length, 0, count, 0, count
static const uint8_t both_handles[] = {SEARCH_HEADER(0, 2, 17), RECORD(0), RECORD(1), 0};
static const uint8_t hid_handle[] = {SEARCH_HEADER(0, 1, 9), RECORD(0), 0};
static const uint8_t pnp_handle[] = {SEARCH_HEADER(19, 1, 9), RECORD(1), 0};
static const uint8_t empty_search[] = {HCI_ACL, 0x32, HCI_ACL_FIRST,          14, 0, 10, 0,
                                       70,      0,    SEARCH_HEADER(0, 0, 5), 0};
static const uint8_t empty_attributes[] = {
    HCI_ACL, 0x32, HCI_ACL_FIRST, 15, 0, 11, 0, 67, 0, SDP_SEARCH_ATTRIBUTE_REPLY, 0, 0, 0, 6,
    0,       3,    0x36,          0,  0, 0};

typedef struct {
    uint8_t type, handle, flags, acl_size[2], length[2], channel[2];
    uint8_t pdu, transaction[2], parameters[15];
} SearchReply;

_Static_assert(sizeof(SearchReply) == 27 && offsetof(SearchReply, pdu) == 9, "SDP search response");

typedef struct {
    uint8_t handle, transaction[2];
} SearchRequest;

static void search_reply(SearchRequest origin, unsigned service, unsigned request)
{
    SearchReply reply;
    unsigned size;
    if (request == SEARCH_ATTRIBUTE) {
        size = sizeof empty_attributes;
        memcpy(&reply, empty_attributes, size);
    } else if (service != SDP_ALL && service != SDP_PNP && service != SDP_HID) {
        size = sizeof empty_search;
        memcpy(&reply, empty_search, size);
    } else {
        unsigned length = service == SDP_ALL ? sizeof both_handles : sizeof hid_handle;
        size = offsetof(SearchReply, pdu) + length;
        reply.type = HCI_ACL;
        reply.flags = HCI_ACL_FIRST;
        reply.acl_size[0] = length + 4;
        reply.acl_size[1] = 0;
        reply.length[0] = length;
        reply.length[1] = 0;
        const uint8_t *handles = service == SDP_ALL   ? both_handles
                                 : service == SDP_PNP ? pnp_handle
                                                      : hid_handle;
        memcpy((uint8_t *)&reply + offsetof(SearchReply, pdu), handles, length);
    }
    reply.handle = origin.handle;
    const uint8_t *channel = (const uint8_t *)&controller.channels.remote_sdp;
    reply.channel[0] = channel[0];
    reply.channel[1] = channel[1];
    reply.transaction[0] = origin.transaction[0];
    reply.transaction[1] = origin.transaction[1];
    hci_send_acl((const uint8_t *)&reply + 1, size - 1);
    controller.acl_sent++;
}

static void sdp_receive(uint8_t *packet, uint16_t length, ClassicRequest request)
{
    /* Short search replies keep the transaction from this packet.
     * The paged attribute sender uses the shared transfer state. */
    SearchRequest origin = {.handle = request.handle};
    origin.transaction[0] = request.identifier;
    controller.sdp.transaction[0] = origin.transaction[0];
    origin.transaction[1] = packet[10];
    controller.sdp.transaction[1] = origin.transaction[1];
    switch (packet[8]) {
        case SERVICE_SEARCH:
            packet[8] = 0;
            search_reply(origin, bt_load16(packet + (request.argument[0] == 10 ? 18 : 16)),
                         SERVICE_SEARCH);
            break;
        case SERVICE_ATTRIBUTE: {
            /* Of the big-endian record handle only its second and fourth
             * octets participate in the lookup. */
            uint8_t size = packet[20];
            uint8_t group = packet[14];
            uint8_t continuation = packet[21 + size];
            uint8_t record = packet[16];
            if (!continuation)
                controller.sdp_phase = SDP_IDLE;
            if (group == 1) {
                if (record == 0)
                    sdp_attributes(SDP_HID, SDP_ATTRIBUTE_REPLY);
                else if (record == 1)
                    sdp_attributes(SDP_PNP, SDP_ATTRIBUTE_REPLY);
            }
            break;
        }
        case SEARCH_ATTRIBUTE: {
            packet[8] = 0;
            uint8_t low = packet[16], high = packet[17];
            if (!low && !high) {
                low = packet[18];
                high = packet[19];
            }
            if (packet[length - 3] != 2 && !packet[length - 1])
                controller.sdp_phase = SDP_IDLE;
            unsigned service = low | high << 8;
            if (service == SDP_ALL || service == SDP_HID || service == SDP_PNP)
                sdp_attributes(service, SDP_SEARCH_ATTRIBUTE_REPLY);
            else
                search_reply(origin, service, SEARCH_ATTRIBUTE);
            break;
        }
    }
}

static void hid_control(const uint8_t *packet, uint8_t report)
{
    if (packet[8] == HID_SUSPEND) {
        controller.wired_requested = 1;
    } else if ((packet[8] & 0xa0) != 0xa0) {
        unsigned unsupported =
            packet[8] == HID_GET_REPORT && report == 4 && controller.mode == MODE_BLUETOOTH;
        hid_handshake(unsupported ? 2 : 0);
    }
}

static void xbox_output(const uint8_t *packet, ClassicRequest request)
{
    if (request.identifier != 3 || (controller.rumble_override & 1))
        return;
    controller.motors[MOTOR_LEFT] = request.argument[1] * 255 / 100;
    controller.motors[MOTOR_RIGHT] = packet[14] * 255 / 100;
    board.left = controller.motors[MOTOR_LEFT];
    board.right = controller.motors[MOTOR_RIGHT];
    rumble_update(board.left, board.right);
    if (packet[13])
        controller.rumble.timeout[MOTOR_LEFT] = 30;
    if (packet[14])
        controller.rumble.timeout[MOTOR_RIGHT] = 30;
}

static void hid_interrupt(const uint8_t *packet, ClassicRequest request)
{
    controller.wireless_ready = 1;
    if (packet[8] != HID_DATA_OUT)
        return;
    if (controller.mode == MODE_BLUETOOTH) {
        xbox_output(packet, request);
        return;
    }
    switch (request.identifier) {
        case 1:
            controller.subcommand = packet[19];
            controller.switch_usb = 0;
            if (controller.hid_ready)
                switch_subcommand(packet);
            break;
        case 0x10: {
            uint8_t *report = (uint8_t *)&controller.switch_rumble;
            for (unsigned i = 0; i < sizeof(RumblePacket); ++i)
                report[i] = packet[SWITCH_ACL_PREFIX + i];
            switch_rumble_apply();
            break;
        }
        case 0x11: {
            uint8_t size = packet[2] + 4;
            controller.mcu_length = size;
            for (unsigned i = 0; i < size; ++i)
                controller.mcu_mailbox[i] = packet[i];
            controller.report_flags |= MCU_PENDING;
            break;
        }
    }
}

void classic_acl(uint8_t *packet, uint16_t length, uint8_t handle)
{
    bt_copy16(&controller.classic_channel, packet + 6);
    ClassicRequest request = {.handle = handle};
    uint8_t *argument = (uint8_t *)&controller.channel_argument;
    request.identifier = packet[9];
    controller.request_id = request.identifier;
    request.argument[0] = packet[12];
    argument[0] = request.argument[0];
    request.argument[1] = packet[13];
    argument[1] = request.argument[1];

    uint16_t channel = controller.classic_channel;
    if (channel == SIGNALING_CHANNEL)
        channels_signal(packet, request);
    else if (channel == controller.channels.local_sdp)
        sdp_receive(packet, length, request);
    else if (channel == controller.channels.local_control)
        hid_control(packet, request.identifier);
    else if (channel == controller.channels.local_interrupt)
        hid_interrupt(packet, request);
}
