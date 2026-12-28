#include "bluetooth/hid_input.h"
#include "kernel/heap.h"
#include "bluetooth/channels.h"
#include "bluetooth/classic_session.h"
#include "bluetooth/hci.h"
#include "bluetooth/hid_packet.h"
#include "system/connection.h"
#include "system/pacing.h"

void hid_write_header(unsigned payload, HidInputHeader *header)
{
    header->type = HCI_ACL;
    header->handle = connection_state()->handle;
    header->flags = HCI_ACL_FIRST;
    header->acl_size[0] = payload + 5;
    header->acl_size[1] = (payload + 5) >> 8;
    header->length[0] = payload + 1;
    header->length[1] = (payload + 1) >> 8;
    const uint8_t *channel = (const uint8_t *)&classic_session.channels.remote_interrupt;
    header->channel[0] = channel[0];
    header->channel[1] = channel[1];
    header->transaction = HID_INPUT;
}

void hid_input_header(unsigned payload, HidInputHeader *header)
{
    hid_write_header(payload, header);
}

void hid_send_status(uint8_t status)
{
    typedef struct {
        HidInputHeader header;
        uint8_t report, value, end;
    } Status;
    Status *packet = malloc(24);
    hid_input_header(2, &packet->header);
    packet->report = 2;
    packet->value = status;
    packet->end = 0;
    hci_send_acl((const uint8_t *)packet + 1, packet->header.acl_size[0] + 4);
    pacing_set_sent(pacing_state()->sent + 1);
    free(packet);
}

void hid_handshake(uint8_t result)
{
    uint8_t packet[CLASSIC_REPLY_CAPACITY];
    const uint8_t *channel = (const uint8_t *)&classic_session.channels.remote_control;
    packet[0] = HCI_ACL;
    packet[1] = connection_state()->handle;
    packet[2] = HCI_ACL_FIRST;
    packet[3] = 5;
    packet[4] = 0;
    packet[5] = 1;
    packet[6] = 0;
    packet[7] = channel[0];
    packet[8] = channel[1];
    packet[9] = result;
    hci_send_acl(packet + 1, 9);
    pacing_set_sent(pacing_state()->sent + 1);
}
