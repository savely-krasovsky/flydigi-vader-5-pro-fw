#pragma code_seg(".text.switch_subcommand")
#include "switch/reply.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"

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
    const uint8_t *in = (const uint8_t *)&catalog.command_reply;
    for (uint16_t i = 0; i < packet->header.length[0] - 1; i++)
        out[i] = in[i];
    packet->reply.command = REPORT_MODE;
}

/* Pairing sends the local address in storage order and records the
 * incoming peer from the last byte down. Device info reverses the local
 * address when placing it in the reply. */
void switch_pair_peer(const SwitchPairingRequest *request)
{
    for (unsigned i = 0; i < sizeof controller.peer_address; i++)
        controller.peer_address[sizeof controller.peer_address - 1 - i] = request->address[i];
}

/* Step 4 stops at the first difference. Restarting the exchange
 * reads the address again from the incoming report. */
bool switch_pair_matches(const SwitchPairingRequest *request)
{
    uint8_t matched = 0;
    for (uint8_t i = 0; i < sizeof request->address; ++i) {
        if (controller.peer_address[sizeof request->address - 1 - i] != request->address[i])
            break;
        ++matched;
    }
    return matched == sizeof request->address;
}

void switch_pair_data(SwitchReply *reply)
{
    for (unsigned i = 0; i < sizeof controller.link_key; ++i)
        reply->data[1 + i] = controller.link_key[sizeof controller.link_key - 1 - i] ^ 0xaa;
}

void switch_device_address(SwitchReply *reply)
{
    for (unsigned i = 0; i < sizeof controller.local_address; i++)
        reply->data[4 + i] = controller.local_address[sizeof controller.local_address - 1 - i];
}

/* SI clears each reply byte immediately after writing its user value. */
void switch_save_user(uint8_t *dest, const uint8_t *bytes, uint8_t *reply, unsigned length)
{
    for (unsigned i = 0; i < length; i++) {
        dest[i] = bytes[i];
        reply[i] = 0;
    }
}

#pragma code_seg()
