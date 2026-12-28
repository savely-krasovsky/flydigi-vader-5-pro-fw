#include "switch/acknowledge.h"
#include "bluetooth/hci.h"
#include "bluetooth/hid_packet.h"
#include "driver/charger.h"
#include "driver/charger_detect.h"
#include "input/reports.h"
#include "switch/reply.h"
#include "switch/session_state.h"
#include "switch/subcommand.h"
#include "system/battery.h"
#include "system/pacing.h"

/* Subcommand replies use the charger state. Periodic reports consult the
 * filtered charge level instead. */
void switch_reply_input(SwitchReplyPacket *packet)
{
    uint8_t *input = (uint8_t *)&packet->reply.input;
    const uint8_t *state = (const uint8_t *)&gamepad_reports()->switch_input;
    for (unsigned i = 0; i < sizeof packet->reply.input; ++i)
        input[i] = state[i];
    if (charger_active()) {
        packet->reply.input.shared |= 0x80;
        if (battery_state()->charge_status != CHARGE_STATUS_FULL)
            packet->reply.battery |= 0x10;
    }
}

void switch_acknowledge(void)
{
    uint8_t buffer[SWITCH_PACKET_CAPACITY];
    SwitchReplyPacket *packet = (SwitchReplyPacket *)buffer;
    SwitchReply *reply = &packet->reply;
    /* The header is prepared even on USB. Only the reply goes to the
     * endpoint mailbox, while ACL starts after the H4 packet type. */
    switch_session.hid_length = sizeof *reply;
    hid_write_header(sizeof *reply, &packet->header);
    const uint8_t *src = (const uint8_t *)&command_reply;
    uint8_t *dest = (uint8_t *)reply;
    for (unsigned i = 0; i < sizeof *reply; i++)
        dest[i] = src[i];
    reply->ack = 0x80;
    reply->command = switch_session.subcommand;
    reply->data[0] = 3;
    reply->timestamp = battery_state()->sample_time;
    reply->battery = battery_state()->code;
    switch_reply_input(packet);
    if (switch_session.usb) {
        for (unsigned i = 0; i < sizeof *reply; i++)
            gamepad_work_report()->bytes[i] = dest[i];
        switch_session.reply_pending = 1;
    } else {
        hci_send_acl(buffer + 1, packet->header.acl_size[0] + 4);
        pacing_set_sent(pacing_state()->sent + 1);
    }
}
