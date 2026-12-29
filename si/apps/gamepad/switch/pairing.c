#include "apps/gamepad/switch/pairing.h"
#include "include_lib/btstack/hid_packet.h"
#include "apps/gamepad/switch/reply.h"
#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/state/flags.h"
#include "apps/gamepad/state/peers.h"
#include "apps/gamepad/usb/hid.h"
#include <stdbool.h>

enum { PAIR_ADDRESS = 1, PAIR_KEY = 2, PAIR_CONFIRM = 3, PAIR_RECONNECT = 4 };

/* The console sends and expects the link key under this mask. */
enum { KEY_MASK = 0xaa };

/* The local address goes out in storage order, and the address of the
 * console is recorded from the last byte down. */
static void pair_address(SwitchReply *reply, const SwitchPairingRequest *request)
{
    switch_copy_payload(reply, &pairing_reply, sizeof *reply);
    switch_copy_payload(&reply->data[1], peers_state()->local_address,
                        sizeof peers_state()->local_address);
    peers_set_reversed_address(request->address);
}

static void pairing_step(SwitchReply *reply, uint8_t step)
{
    switch_copy_payload(reply, &command_reply, sizeof *reply);
    reply->ack = ACK_PAIRING;
    reply->command = MANUAL_PAIRING;
    reply->data[0] = step;
}

static void pair_key(SwitchReply *reply)
{
    for (unsigned i = 0; i < sizeof peers_state()->link_key; ++i)
        reply->data[1 + i] =
            peers_state()->link_key[sizeof peers_state()->link_key - 1 - i] ^ KEY_MASK;
    peers_set_dirty(1);
    if (peers_state()->address[0] == VENDOR_ADDRESS_FIRST &&
        peers_state()->address[1] == VENDOR_ADDRESS_SECOND)
        link_flags_set(VENDOR_SESSION);
}

static bool pair_matches(const SwitchPairingRequest *request)
{
    uint8_t matched = 0;
    for (uint8_t i = 0; i < sizeof request->address; ++i) {
        if (peers_state()->address[sizeof request->address - 1 - i] != request->address[i])
            break;
        ++matched;
    }
    return matched == sizeof request->address;
}

/* Wired pairing exchanges addresses before the key and confirmation.
 * The wireless path only returns the final status. */
void switch_pair(SwitchSession *session, SwitchReplyPacket *packet,
                 const SwitchPairingRequest *request)
{
    SwitchReply *reply = &packet->reply;
    /* A concurrent report can replace the shared length while pairing
     * selects a transport. The ACL header publishes it again. */
    volatile uint8_t *length = &session->hid_length;
    *length = sizeof *reply;
    if (!session->usb) {
        *length = sizeof *reply;
        hid_write_header(sizeof *reply, &packet->header);
        pairing_step(reply, PAIR_CONFIRM);
        switch_reply_sample(packet);
        switch_reply_acl(packet);
        return;
    }

    uint8_t step = request->step;
    switch (step) {
        case PAIR_ADDRESS:
            pair_address(reply, request);
            break;
        case PAIR_KEY:
            pairing_step(reply, step);
            pair_key(reply);
            break;
        case PAIR_RECONNECT:
            /* An unknown console starts the exchange again. */
            if (pair_matches(request))
                pairing_step(reply, PAIR_CONFIRM);
            else
                pair_address(reply, request);
            break;
        case PAIR_CONFIRM:
        default:
            pairing_step(reply, PAIR_CONFIRM);
            break;
    }
    switch_reply_sample(packet);
    switch_reply_usb(session, reply);
}
