#include "bluetooth/services.h"
#include "bluetooth/channels.h"
#include "bluetooth/hci.h"
#include "reconstruction/ram.h"

enum {
    FRAGMENT_SIZE = 64,
    PDU_PREFIX = 9, /* L2CAP header plus SDP header */
    SDP_SEQUENCE = 0x36,
    FINAL_OVERHEAD = 3, /* attribute count and zero continuation length */
    MORE_OVERHEAD = 5,  /* plus the next offset */
};

typedef struct {
    uint8_t type, handle, flags, acl_size[2], size[2], channel[2];
    uint8_t pdu, transaction[2], parameters[2], count[2], data[84];
} SdpReply;

enum { DATA_OFFSET = offsetof(SdpReply, data) };

_Static_assert(sizeof(SdpReply) == CLASSIC_REPLY_CAPACITY && _Alignof(SdpReply) == 1 &&
                   DATA_OFFSET == 16,
               "SDP response");

/* The attribute and search paths use short calls to the same header writer. */
#pragma code_seg(".text.sdp.reply")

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

    unsigned parameters = length - PDU_PREFIX;
    reply->parameters[0] = parameters >> 8;
    reply->parameters[1] = parameters;

    uint8_t *packet = (uint8_t *)reply;
    uint8_t trailer;
    unsigned parameter_overhead, trailer_offset;
    if (controller.sdp_phase == SDP_LAST) {
        parameter_overhead = FINAL_OVERHEAD;
        unsigned count = parameters - parameter_overhead;
        reply->count[0] = count >> 8;
        reply->count[1] = count;
        trailer_offset = DATA_OFFSET;
        trailer = 0;
    } else {
        parameter_overhead = MORE_OVERHEAD;
        unsigned count = parameters - parameter_overhead;
        reply->count[0] = count >> 8;
        reply->count[1] = count;
        packet[DATA_OFFSET + count] = 2;
        uint16_t next = controller.sdp.next;
        packet[DATA_OFFSET + count + 1] = next >> 8;
        trailer_offset = DATA_OFFSET + 2;
        trailer = next;
    }
    packet[parameters - parameter_overhead + trailer_offset] = trailer;
}

void sdp_attributes(unsigned service, uint8_t response)
{
    uint8_t packet[sizeof(SdpReply)];
    SdpReply *reply = (SdpReply *)packet;
    SdpTransfer *transfer = &controller.sdp;
    /* An attribute request skips the outer sequence. A search builds a
     * new outer sequence and sends the selected inner record(s) in full. */
    if (controller.sdp_phase == SDP_IDLE) {
        transfer->offset = 0;
        transfer->next = 0;
        controller.sdp_phase = SDP_FIRST;
        if (response == SDP_ATTRIBUTE_REPLY) {
            if (service == SDP_HID) {
                if (controller.mode == MODE_BLUETOOTH) {
                    controller.sdp_record = sdp_services.xbox_records + SDP_SEQUENCE_HEADER;
                    transfer->length = XBOX_HID_SIZE - SDP_SEQUENCE_HEADER;
                } else if (controller.mode == MODE_SWITCH) {
                    controller.sdp_record = sdp_services.switch_records + SDP_SEQUENCE_HEADER;
                    transfer->length = SWITCH_HID_SIZE - SDP_SEQUENCE_HEADER;
                }
            } else if (service == SDP_PNP) {
                if (controller.mode == MODE_BLUETOOTH) {
                    controller.sdp_record =
                        sdp_services.xbox_records + XBOX_HID_SIZE + SDP_SEQUENCE_HEADER;
                    transfer->length = XBOX_PNP_SIZE - SDP_SEQUENCE_HEADER;
                } else if (controller.mode == MODE_SWITCH) {
                    controller.sdp_record =
                        sdp_services.switch_records + SWITCH_HID_SIZE + SDP_SEQUENCE_HEADER;
                    transfer->length = SWITCH_PNP_SIZE - SDP_SEQUENCE_HEADER;
                }
            }
            transfer->next = FRAGMENT_SIZE;
            sdp_header(reply, FRAGMENT_SIZE + PDU_PREFIX + MORE_OVERHEAD, SDP_ATTRIBUTE_REPLY);
            const uint8_t *record = controller.sdp_record;
            for (unsigned i = 0; i < FRAGMENT_SIZE; i++)
                packet[DATA_OFFSET + i] = record[i];
        } else if (response == SDP_SEARCH_ATTRIBUTE_REPLY) {
            if (service == SDP_ALL) {
                if (controller.mode == MODE_BLUETOOTH) {
                    controller.sdp_record = sdp_services.xbox_records;
                    transfer->length = XBOX_HID_SIZE + XBOX_PNP_SIZE;
                } else if (controller.mode == MODE_SWITCH) {
                    controller.sdp_record = sdp_services.switch_records;
                    transfer->length = SWITCH_HID_SIZE + SWITCH_PNP_SIZE;
                }
            } else if (service == SDP_PNP) {
                if (controller.mode == MODE_BLUETOOTH) {
                    controller.sdp_record = sdp_services.xbox_records + XBOX_HID_SIZE;
                    transfer->length = XBOX_PNP_SIZE;
                } else if (controller.mode == MODE_SWITCH) {
                    controller.sdp_record = sdp_services.switch_records + SWITCH_HID_SIZE;
                    transfer->length = SWITCH_PNP_SIZE;
                }
            } else if (service == SDP_HID) {
                if (controller.mode == MODE_BLUETOOTH) {
                    controller.sdp_record = sdp_services.xbox_records;
                    transfer->length = XBOX_HID_SIZE;
                } else if (controller.mode == MODE_SWITCH) {
                    controller.sdp_record = sdp_services.switch_records;
                    transfer->length = SWITCH_HID_SIZE;
                }
            }
            transfer->next = FRAGMENT_SIZE;
            sdp_header(reply, FRAGMENT_SIZE + PDU_PREFIX + MORE_OVERHEAD,
                       SDP_SEARCH_ATTRIBUTE_REPLY);
            reply->data[0] = SDP_SEQUENCE;
            reply->data[1] = transfer->length >> 8;
            reply->data[2] = transfer->length;
            const uint8_t *record = controller.sdp_record;
            for (unsigned i = SDP_SEQUENCE_HEADER; i < FRAGMENT_SIZE; i++)
                packet[DATA_OFFSET + i] = record[i];
        }
    } else if (transfer->next + FRAGMENT_SIZE <= transfer->length + (SDP_SEQUENCE_HEADER - 1)) {
        controller.sdp_phase = SDP_CONTINUE;
        transfer->offset = transfer->next;
        transfer->next += FRAGMENT_SIZE;
        sdp_header(reply, FRAGMENT_SIZE + PDU_PREFIX + MORE_OVERHEAD, response);
        const uint8_t *record = controller.sdp_record;
        uint16_t offset = transfer->offset;
        for (unsigned i = 0; i < FRAGMENT_SIZE; i++)
            packet[DATA_OFFSET + i] = sdp_record_byte(record, offset, i);
    } else {
        controller.sdp_phase = SDP_LAST;
        transfer->offset = transfer->next;
        /* The original narrows the residual length before counting
         * the two length octets. A one-octet tail does not complete. */
        unsigned remainder = transfer->length - transfer->offset;
        sdp_header(reply, (uint16_t)(remainder + SDP_SEQUENCE_HEADER + PDU_PREFIX + FINAL_OVERHEAD),
                   response);
        const uint8_t *record = controller.sdp_record;
        uint16_t offset = transfer->offset;
        for (uint8_t i = 0; i < (uint16_t)(remainder + 1) + sizeof reply->count; i++)
            packet[DATA_OFFSET + i] = sdp_record_byte(record, offset, i);
    }

    hci_send_acl(packet + 1, reply->acl_size[0] + 4);
    controller.acl_sent++;
}
