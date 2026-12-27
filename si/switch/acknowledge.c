#pragma code_seg(".text.switch.reports")
#include "switch/subcommand.h"
#include "bluetooth/hid_packet.h"
#include "reconstruction/catalog.h"

_Static_assert(sizeof(SwitchReplyPacket) <= SWITCH_PACKET_CAPACITY &&
                   _Alignof(SwitchReplyPacket) == 1,
               "Switch HID reply buffer");

/* Subcommand replies use the charger state. Periodic reports consult the
 * filtered charge level instead. */
void switch_reply_input(SwitchReplyPacket *packet)
{
    uint8_t *input = (uint8_t *)&packet->reply.input;
    const uint8_t *state = (const uint8_t *)&controller.switch_input;
    for (unsigned i = 0; i < sizeof packet->reply.input; ++i)
        input[i] = state[i];
    if (controller.charge_active) {
        packet->reply.input.shared |= 0x80;
        if (controller.charge_status != CHARGE_STATUS_FULL)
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
    controller.hid_length = sizeof *reply;
    hid_write_header(sizeof *reply, &packet->header);
    const uint8_t *src = (const uint8_t *)&catalog.command_reply;
    uint8_t *dest = (uint8_t *)reply;
    for (unsigned i = 0; i < sizeof *reply; i++)
        dest[i] = src[i];
    reply->ack = 0x80;
    reply->command = controller.subcommand;
    reply->data[0] = 3;
    reply->timestamp = controller.sample_time;
    reply->battery = controller.battery_code;
    switch_reply_input(packet);
    if (controller.switch_usb) {
        for (unsigned i = 0; i < sizeof *reply; i++)
            controller.report_work.bytes[i] = dest[i];
        controller.reply_pending = 1;
    } else {
        hci_send_acl(buffer + 1, packet->header.acl_size[0] + 4);
        controller.acl_sent++;
    }
}
