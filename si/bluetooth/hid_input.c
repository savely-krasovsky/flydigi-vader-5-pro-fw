#include "bluetooth/hid_packet.h"
#include "system/heap.h"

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
    controller.acl_sent++;
    free(packet);
}
