#include "bluetooth/services.h"
#include "bluetooth/channels.h"
#include "bluetooth/hci.h"
#include "reconstruction/ram.h"

enum { FRAGMENT_SIZE = 64, SEQUENCE_HEADER = 3 };

typedef struct {
    uint8_t type, handle, flags, acl_size[2], size[2], channel[2];
    uint8_t pdu, transaction[2], parameters[2], count[2], data[84];
} SdpReply;

_Static_assert(sizeof(SdpReply) == 100 && offsetof(SdpReply, data) == 16, "SDP response");

/* HCI and L2CAP lengths are little endian. All SDP fields including the
 * two-byte continuation offset are sent most significant octet first. */
static void sdp_header(SdpReply *reply, unsigned length, uint8_t response)
{
    reply->type = HCI_ACL;
    reply->handle = controller.connection_handle;
    reply->flags = HCI_ACL_FIRST;
    reply->acl_size[0] = length;
    reply->acl_size[1] = length >> 8;
    reply->size[0] = length - 4;
    reply->size[1] = (length - 4) >> 8;
    reply->channel[0] = controller.channels.remote_sdp;
    reply->channel[1] = controller.channels.remote_sdp >> 8;
    reply->pdu = response;
    reply->transaction[0] = controller.sdp.transaction[0];
    reply->transaction[1] = controller.sdp.transaction[1];
    reply->parameters[0] = (length - 9) >> 8;
    reply->parameters[1] = length - 9;
    unsigned count = length - (controller.sdp_phase == SDP_LAST ? 12 : 14);
    reply->count[0] = count >> 8;
    reply->count[1] = count;
    if (controller.sdp_phase == SDP_LAST) {
        reply->data[count] = 0;
    } else {
        reply->data[count] = 2;
        reply->data[count + 1] = controller.sdp.next >> 8;
        reply->data[count + 2] = controller.sdp.next;
    }
}

static void select_record(unsigned service, uint8_t response)
{
    const uint8_t *database;
    if (controller.mode == MODE_SWITCH)
        database = switch_services;
    else if (controller.mode == MODE_BLUETOOTH)
        database = xbox_services;
    else
        return;

    const uint8_t *hid = database + SEQUENCE_HEADER;
    unsigned hid_size = (hid[1] << 8) | hid[2];
    const uint8_t *pnp = hid + SEQUENCE_HEADER + hid_size;
    unsigned pnp_size = (pnp[1] << 8) | pnp[2];
    if (response == SDP_ATTRIBUTE_REPLY) {
        if (service == SDP_PNP) {
            controller.sdp_record = pnp;
            controller.sdp.length = pnp_size;
        } else if (service == SDP_HID) {
            controller.sdp_record = hid;
            controller.sdp.length = hid_size;
        }
    } else if (service == SDP_PNP) {
        controller.sdp_record = pnp - SEQUENCE_HEADER;
        controller.sdp.length = pnp_size + SEQUENCE_HEADER;
    } else if (service == SDP_HID || service == SDP_ALL) {
        controller.sdp_record = database;
        controller.sdp.length =
            service == SDP_HID ? hid_size + SEQUENCE_HEADER : (database[1] << 8) | database[2];
    }
}

void sdp_attributes(unsigned service, uint8_t response)
{
    SdpReply reply;
    SdpTransfer *transfer = &controller.sdp;
    if (controller.sdp_phase == SDP_IDLE) {
        transfer->offset = 0;
        transfer->next = 0;
        controller.sdp_phase = SDP_FIRST;
        select_record(service, response);
        transfer->next = FRAGMENT_SIZE;
        sdp_header(&reply, FRAGMENT_SIZE + 14, response);
        unsigned start = 0;
        if (response == SDP_SEARCH_ATTRIBUTE_REPLY) {
            reply.data[0] = 0x36;
            reply.data[1] = transfer->length >> 8;
            reply.data[2] = transfer->length;
            start = SEQUENCE_HEADER;
        }
        for (unsigned i = start; i < FRAGMENT_SIZE; i++)
            reply.data[i] = controller.sdp_record[i];
    } else {
        transfer->offset = transfer->next;
        if (transfer->next + FRAGMENT_SIZE < transfer->length + SEQUENCE_HEADER) {
            controller.sdp_phase = SDP_CONTINUE;
            transfer->next += FRAGMENT_SIZE;
            sdp_header(&reply, FRAGMENT_SIZE + 14, response);
            for (unsigned i = 0; i < FRAGMENT_SIZE; i++)
                reply.data[i] = controller.sdp_record[transfer->offset + i];
        } else {
            controller.sdp_phase = SDP_LAST;
            /* The original narrows the residual length before counting
             * the two length octets. A one-octet tail does not complete. */
            uint16_t remainder = transfer->length + 1 - transfer->offset;
            sdp_header(&reply, (uint16_t)(remainder + 14), response);
            for (uint8_t i = 0; i < remainder + sizeof reply.count; i++)
                reply.data[i] = controller.sdp_record[transfer->offset + i];
        }
    }
    hci_send_acl((const uint8_t *)&reply + 1, reply.acl_size[0] + 4);
    controller.acl_sent++;
}
