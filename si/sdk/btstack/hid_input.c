#include "include_lib/btstack/hid_input.h"
#include "include_lib/btstack/channels.h"
#include "btstack/classic_session.h"
#include "include_lib/btstack/hci.h"
#include "include_lib/btstack/hid_packet.h"
#include "include_lib/btstack/le_packet.h"
#include "system/connection.h"
#include "system/pacing.h"

static void write_header(HidInputHeader *header, unsigned payload, const uint16_t *channel,
                         uint8_t transaction)
{
    unsigned length = payload + sizeof header->transaction;
    header->type = HCI_ACL;
    header->handle = connection_state()->handle;
    header->flags = HCI_ACL_FIRST;
    header->acl_size[0] = length + L2CAP_HEADER;
    header->acl_size[1] = (length + L2CAP_HEADER) >> 8;
    header->length[0] = length;
    header->length[1] = length >> 8;
    const uint8_t *bytes = (const uint8_t *)channel;
    header->channel[0] = bytes[0];
    header->channel[1] = bytes[1];
    header->transaction = transaction;
}

void hid_write_header(unsigned payload, HidInputHeader *header)
{
    write_header(header, payload, &classic_session.channels.remote_interrupt, HID_INPUT);
}

void hid_input_header(unsigned payload, HidInputHeader *header)
{
    hid_write_header(payload, header);
}

void hid_send_report(const HidInputHeader *header)
{
    hci_send_acl((const uint8_t *)header + H4_HANDLE, header->acl_size[0] + L2CAP_HEADER);
    pacing_set_sent(pacing_state()->sent + 1);
}

void hid_handshake(uint8_t result)
{
    HidInputHeader packet;
    write_header(&packet, 0, &classic_session.channels.remote_control, result);
    hid_send_report(&packet);
}
