#include "bluetooth/hid_input.h"
#include "bluetooth/hci.h"
#include "reconstruction/ram.h"
#include "system/heap.h"

enum { HID_INPUT = 0xa1 };

void hid_input_header(unsigned payload, HidInputHeader *header)
{
    header->type = HCI_ACL;
    header->handle = controller.connection_handle;
    header->flags = HCI_ACL_FIRST;
    header->acl_size[0] = payload + 5;
    header->acl_size[1] = (payload + 5) >> 8;
    header->length[0] = payload + 1;
    header->length[1] = (payload + 1) >> 8;
    header->channel[0] = controller.channels.remote_interrupt;
    header->channel[1] = controller.channels.remote_interrupt >> 8;
    header->transaction = HID_INPUT;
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
