#include "switch/reply.h"
#include "system/peers.h"

enum { REPLY = 0x21 };

const SwitchReply pairing_reply = {
    .id = REPLY,
    .timestamp = 0x74,
    .battery = 0x60,
    .input = {.left_stick = {0x52, 0xd7, 0x7e}, .right_stick = {0x4a, 0x18, 0x7a}},
    .vibration = 12,
    .ack = 0x81,
    .command = MANUAL_PAIRING,
    .data = {1, [8] = 0x25, 8, 'P', 'r', 'o', ' ', 'C', 'o', 'n', 't', 'r', 'o', 'l', 'l', 'e', 'r',
             [30] = 0x68}};

const SwitchReply command_reply = {
    .id = REPLY,
    .timestamp = 0x74,
    .battery = 0x60,
    .input = {.left_stick = {0x52, 0xd7, 0x7e}, .right_stick = {0x4a, 0x18, 0x7a}},
    .vibration = 12,
    .ack = 0x80,
    .command = SHIPMENT_STATE};

const SwitchReply device_reply = {
    .id = REPLY,
    .timestamp = 0x15,
    .battery = 0x60,
    .input = {.left_stick = {0x4f, 0xe7, 0x7e}, .right_stick = {0x4a, 0xb8, 0x79}},
    .vibration = 15,
    .ack = 0x82,
    .command = DEVICE_INFO,
    .data = {3, 0x48, 3, 2, 0x98, 0xb6, 0xe9, 0x7a, 0xf3, 0xc9, 1, 2}};

const SwitchReply mcu_reply = {
    .id = REPLY,
    .timestamp = 0xb5,
    .battery = 0x60,
    .input = {.left_stick = {0x52, 0x07, 0x7d}, .right_stick = {0x49, 0x28, 0x77}},
    .ack = 0xa0,
    .command = MCU_CONFIG,
    .data = {1, 0, 0xff, 0, 3, 0, 5, 1, [33] = 0x5c}};

void switch_copy_payload(void *dest, const void *source, unsigned count)
{
    uint8_t *out = dest;
    const uint8_t *in = source;
    for (unsigned i = 0; i < count; i++)
        out[i] = in[i];
}

/* The fixed reply fits in the low length byte. L2CAP counts the
 * preceding HID transaction byte as part of its payload. */
void switch_mode_reply(SwitchReplyPacket *packet)
{
    uint8_t *out = (uint8_t *)&packet->reply;
    const uint8_t *in = (const uint8_t *)&command_reply;
    for (uint16_t i = 0; i < packet->header.length[0] - 1; i++)
        out[i] = in[i];
    packet->reply.command = REPORT_MODE;
}

/* Pairing sends the local address in storage order and records the
 * incoming peer from the last byte down. Device info reverses the local
 * address when placing it in the reply. */
void switch_pair_peer(const SwitchPairingRequest *request)
{
    peers_set_reversed_address(request->address);
}

/* Step 4 stops at the first difference. Restarting the exchange
 * reads the address again from the incoming report. */
bool switch_pair_matches(const SwitchPairingRequest *request)
{
    uint8_t matched = 0;
    for (uint8_t i = 0; i < sizeof request->address; ++i) {
        if (peers_state()->address[sizeof request->address - 1 - i] != request->address[i])
            break;
        ++matched;
    }
    return matched == sizeof request->address;
}

void switch_pair_data(SwitchReply *reply)
{
    for (unsigned i = 0; i < sizeof peers_state()->link_key; ++i)
        reply->data[1 + i] = peers_state()->link_key[sizeof peers_state()->link_key - 1 - i] ^ 0xaa;
}

void switch_device_address(SwitchReply *reply)
{
    for (unsigned i = 0; i < sizeof peers_state()->local_address; i++)
        reply->data[4 + i] =
            peers_state()->local_address[sizeof peers_state()->local_address - 1 - i];
}

/* SI clears each reply byte immediately after writing its user value. */
void switch_save_user(uint8_t *dest, const uint8_t *bytes, uint8_t *reply, unsigned length)
{
    for (unsigned i = 0; i < length; i++) {
        dest[i] = bytes[i];
        reply[i] = 0;
    }
}
