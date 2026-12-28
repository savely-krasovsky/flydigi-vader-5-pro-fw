#include "bluetooth/channels.h"
#include "bluetooth/classic_session.h"
#include "bluetooth/hci.h"
#include "bluetooth/hid_input.h"
#include "system/connection.h"
#include "system/pacing.h"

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
