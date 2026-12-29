#include "apps/gamepad/switch/reply.h"
#include "include_lib/btstack/hci.h"
#include "include_lib/btstack/hid_packet.h"
#include "apps/gamepad/input/reports.h"
#include "apps/gamepad/switch/acknowledge.h"
#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/power/battery.h"
#include "system/pacing.h"
#include "apps/gamepad/state/peers.h"

enum { REPLY = 0x21 };

/* The timestamp, the battery and the input are placeholders. */

const SwitchReply pairing_reply = {
    .id = REPLY,
    .timestamp = 0x74,
    .battery = 0x60,
    .input = {.left_stick = {0x52, 0xd7, 0x7e}, .right_stick = {0x4a, 0x18, 0x7a}},
    .vibration = 12,
    .ack = ACK_PAIRING,
    .command = MANUAL_PAIRING,
    .data = {1, [8] = 0x25, 8, 'P', 'r', 'o', ' ', 'C', 'o', 'n', 't', 'r', 'o', 'l', 'l', 'e', 'r',
             [30] = 0x68}};

const SwitchReply command_reply = {
    .id = REPLY,
    .timestamp = 0x74,
    .battery = 0x60,
    .input = {.left_stick = {0x52, 0xd7, 0x7e}, .right_stick = {0x4a, 0x18, 0x7a}},
    .vibration = 12,
    .ack = ACK_PLAIN,
    .command = SHIPMENT_STATE};

const SwitchReply device_reply = {
    .id = REPLY,
    .timestamp = 0x15,
    .battery = 0x60,
    .input = {.left_stick = {0x4f, 0xe7, 0x7e}, .right_stick = {0x4a, 0xb8, 0x79}},
    .vibration = 15,
    .ack = ACK_DEVICE,
    .command = DEVICE_INFO,
    .data = {3, 0x48, 3, 2, 0x98, 0xb6, 0xe9, 0x7a, 0xf3, 0xc9, 1, 2}};

const SwitchReply mcu_reply = {
    .id = REPLY,
    .timestamp = 0xb5,
    .battery = 0x60,
    .input = {.left_stick = {0x52, 0x07, 0x7d}, .right_stick = {0x49, 0x28, 0x77}},
    .ack = ACK_MCU,
    .command = MCU_CONFIG,
    .data = {1, 0, 0xff, 0, 3, 0, 5, 1, [33] = 0x5c}};

void switch_copy_payload(void *dest, const void *source, unsigned count)
{
    uint8_t *out = dest;
    const uint8_t *in = source;
    for (unsigned i = 0; i < count; i++)
        out[i] = in[i];
}

/* A concurrent report can replace the shared length, so the header takes
 * the size of the reply and not the length. */
void switch_reply_prepare(SwitchSession *session, SwitchReplyPacket *packet,
                          const SwitchReply *pattern)
{
    session->hid_length = sizeof packet->reply;
    hid_write_header(sizeof packet->reply, &packet->header);
    switch_copy_payload(&packet->reply, pattern, sizeof packet->reply);
}

void switch_reply_command(SwitchSession *session, SwitchReplyPacket *packet, uint8_t command)
{
    switch_reply_prepare(session, packet, &command_reply);
    packet->reply.command = command;
}

/* The fixed reply fits in the low length byte. L2CAP counts the
 * preceding HID transaction byte as part of its payload. */
void switch_reply_mode(SwitchSession *session, SwitchReplyPacket *packet)
{
    session->hid_length = sizeof packet->reply;
    hid_write_header(sizeof packet->reply, &packet->header);
    switch_copy_payload(&packet->reply, &command_reply, packet->header.length[0] - 1u);
    packet->reply.command = REPORT_MODE;
}

/* Pairing sends the local address in storage order. This reply has it
 * reversed. */
void switch_reply_device(SwitchSession *session, SwitchReplyPacket *packet)
{
    enum { ADDRESS_OFFSET = 4 };
    switch_reply_prepare(session, packet, &device_reply);
    for (unsigned i = 0; i < sizeof peers_state()->local_address; i++)
        packet->reply.data[ADDRESS_OFFSET + i] =
            peers_state()->local_address[sizeof peers_state()->local_address - 1 - i];
}

void switch_reply_sample(SwitchReplyPacket *packet)
{
    packet->reply.timestamp = battery_state()->sample_time;
    packet->reply.battery = battery_state()->code;
    switch_reply_input(packet);
}

void switch_reply_usb(SwitchSession *session, const SwitchReply *reply)
{
    switch_copy_payload(gamepad_work_report()->bytes, reply, sizeof *reply);
    /* The endpoint may take the reply as soon as this byte is set. */
    volatile uint8_t *pending = &session->reply_pending;
    *pending = 1;
}

void switch_reply_acl(const SwitchReplyPacket *packet)
{
    hci_send_acl((const uint8_t *)packet + 1, packet->header.acl_size[0] + SWITCH_ACL_HEADER);
    pacing_set_sent(pacing_state()->sent + 1);
}

void switch_reply_send(SwitchSession *session, SwitchReplyPacket *packet)
{
    switch_reply_sample(packet);
    if (session->usb)
        switch_reply_usb(session, &packet->reply);
    else
        switch_reply_acl(packet);
}
