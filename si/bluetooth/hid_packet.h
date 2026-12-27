#ifndef SI_HID_PACKET_H
#define SI_HID_PACKET_H

#include "bluetooth/hid_input.h"
#include "bluetooth/hci.h"
#include "reconstruction/ram.h"

enum { HID_INPUT = 0xa1 };

static inline void hid_write_header(unsigned payload, HidInputHeader *header)
{
    header->type = HCI_ACL;
    header->handle = controller.connection_handle;
    header->flags = HCI_ACL_FIRST;
    header->acl_size[0] = payload + 5;
    header->acl_size[1] = (payload + 5) >> 8;
    header->length[0] = payload + 1;
    header->length[1] = (payload + 1) >> 8;
    const uint8_t *channel = (const uint8_t *)&controller.channels.remote_interrupt;
    header->channel[0] = channel[0];
    header->channel[1] = channel[1];
    header->transaction = HID_INPUT;
}

#endif
