#include "sdk/btstack/sdp.h"
#include "base/state.h"
#include "include_lib/btstack/channels.h"
#include "sdk/btstack/classic_session.h"
#include "include_lib/btstack/hci.h"
#include "include_lib/btstack/le_packet.h"
#include "sdk/btstack/services.h"
#include "system/connection.h"
#include "system/mode_state.h"
#include "system/pacing.h"
#include <stdbool.h>

MODULE_STATE const uint8_t *sdp_record;

enum {
    FRAGMENT_SIZE = 64,
    PDU_PREFIX = 9,      /* L2CAP header plus SDP header */
    SDP_SEQUENCE = 0x36, /* a sequence with a size of two octets */
    FINAL_OVERHEAD = 3,  /* attribute count and zero continuation length */
    MORE_OVERHEAD = 5,   /* plus the next offset */
};

typedef struct {
    uint8_t type, handle, flags, acl_size[2], size[2], channel[2];
    uint8_t pdu, transaction[2], parameters[2], count[2], data[84];
} SdpReply;

enum { DATA_OFFSET = offsetof(SdpReply, data) };

_Static_assert(sizeof(SdpReply) == CLASSIC_REPLY_CAPACITY && _Alignof(SdpReply) == 1 &&
                   DATA_OFFSET == 16,
               "SDP response");

/* The fields of SDP are big endian, unlike those of HCI and L2CAP. */
static void sdp_header(SdpReply *reply, unsigned length, uint8_t response)
{
    reply->type = HCI_ACL;
    reply->handle = connection_state()->handle;
    reply->flags = HCI_ACL_FIRST;
    reply->acl_size[0] = length;
    reply->acl_size[1] = length >> 8;
    reply->size[0] = length - L2CAP_HEADER;
    reply->size[1] = (length - L2CAP_HEADER) >> 8;
    reply->channel[0] = classic_session.channels.remote_sdp;
    reply->channel[1] = classic_session.channels.remote_sdp >> 8;
    reply->pdu = response;
    reply->transaction[0] = classic_session.sdp.transaction[0];
    reply->transaction[1] = classic_session.sdp.transaction[1];

    unsigned parameters = length - PDU_PREFIX;
    reply->parameters[0] = parameters >> 8;
    reply->parameters[1] = parameters;

    bool last = classic_session.sdp_phase == SDP_LAST;
    unsigned count = parameters - (last ? FINAL_OVERHEAD : MORE_OVERHEAD);
    reply->count[0] = count >> 8;
    reply->count[1] = count;
    uint8_t *continuation = (uint8_t *)reply + DATA_OFFSET + count;
    if (last) {
        continuation[0] = 0;
    } else {
        continuation[0] = SDP_CONTINUATION_SIZE;
        uint16_t next = classic_session.sdp.next;
        continuation[1] = next >> 8;
        continuation[2] = next;
    }
}

typedef struct {
    const uint8_t *records;
    uint16_t hid_size, pnp_size;
} ModeRecords;

static const ModeRecords xbox = {sdp_services.xbox_records, XBOX_HID_SIZE, XBOX_PNP_SIZE};
static const ModeRecords console = {sdp_services.switch_records, SWITCH_HID_SIZE, SWITCH_PNP_SIZE};

/* In another mode, or for another service, the last record stays selected. */
static void select_record(unsigned service, uint8_t response)
{
    const ModeRecords *source;
    if (mode_state()->mode == MODE_BLUETOOTH)
        source = &xbox;
    else if (mode_state()->mode == MODE_SWITCH)
        source = &console;
    else
        return;

    const uint8_t *record = source->records;
    uint16_t length;
    if (service == SDP_HID) {
        length = source->hid_size;
    } else if (service == SDP_PNP) {
        record += source->hid_size;
        length = source->pnp_size;
    } else if (service == SDP_ALL && response == SDP_SEARCH_ATTRIBUTE_REPLY) {
        length = source->hid_size + source->pnp_size;
    } else {
        return;
    }
    /* The records begin with an outer sequence. A search has one of its own in
     * that place. An attribute request gets the record without any. */
    if (response == SDP_ATTRIBUTE_REPLY) {
        record += SDP_SEQUENCE_HEADER;
        length -= SDP_SEQUENCE_HEADER;
    }
    sdp_record = record;
    classic_session.sdp.length = length;
}

static void first_fragment(SdpReply *reply, unsigned service, uint8_t response)
{
    SdpTransfer *transfer = &classic_session.sdp;
    select_record(service, response);
    transfer->next = FRAGMENT_SIZE;
    sdp_header(reply, FRAGMENT_SIZE + PDU_PREFIX + MORE_OVERHEAD, response);
    unsigned start = 0;
    if (response == SDP_SEARCH_ATTRIBUTE_REPLY) {
        reply->data[0] = SDP_SEQUENCE;
        reply->data[1] = transfer->length >> 8;
        reply->data[2] = transfer->length;
        start = SDP_SEQUENCE_HEADER;
    }
    const uint8_t *record = sdp_record;
    for (unsigned i = start; i < FRAGMENT_SIZE; i++)
        reply->data[i] = record[i];
}

/* This does not return if size is over 255. */
static void copy_fragment(SdpReply *reply, unsigned size)
{
    const uint8_t *record = sdp_record;
    uint16_t offset = classic_session.sdp.offset;
    uint8_t *packet = (uint8_t *)reply;
    for (uint8_t i = 0; i < size; i++)
        packet[DATA_OFFSET + i] = sdp_record_byte(record, offset, i);
}

void sdp_attributes(unsigned service, uint8_t response)
{
    uint8_t packet[sizeof(SdpReply)];
    SdpReply *reply = (SdpReply *)packet;
    SdpTransfer *transfer = &classic_session.sdp;
    if (classic_session.sdp_phase == SDP_IDLE) {
        transfer->offset = 0;
        transfer->next = 0;
        classic_session.sdp_phase = SDP_FIRST;
        first_fragment(reply, service, response);
    } else if (transfer->next + FRAGMENT_SIZE <= transfer->length + (SDP_SEQUENCE_HEADER - 1)) {
        classic_session.sdp_phase = SDP_CONTINUE;
        transfer->offset = transfer->next;
        transfer->next += FRAGMENT_SIZE;
        sdp_header(reply, FRAGMENT_SIZE + PDU_PREFIX + MORE_OVERHEAD, response);
        copy_fragment(reply, FRAGMENT_SIZE);
    } else {
        classic_session.sdp_phase = SDP_LAST;
        transfer->offset = transfer->next;
        /* The outer sequence shifts the data by its header, so a remainder of -2
         * leaves one octet to send. The size then wraps and the task hangs. */
        unsigned remainder = transfer->length - transfer->offset;
        sdp_header(reply, (uint16_t)(remainder + SDP_SEQUENCE_HEADER + PDU_PREFIX + FINAL_OVERHEAD),
                   response);
        copy_fragment(reply, (uint16_t)(remainder + 1) + sizeof reply->count);
    }

    hci_send_acl(packet + H4_HANDLE, reply->acl_size[0] + L2CAP_HEADER);
    pacing_set_sent(pacing_state()->sent + 1);
}
