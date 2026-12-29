#ifndef SI_ATT_PACKET_H
#define SI_ATT_PACKET_H

#include "include_lib/btstack/att.h"
#include "include_lib/btstack/le_packet.h"

enum { ATT_CID = 4, ATT_READ_CAPACITY = 255 };
enum { ACL_SIZE = 3, L2CAP_SIZE = 5, ATT_OPCODE = 9, ATT_VALUE = 10 };

/* Offsets in a received packet, which begins with the handle. A signal has its
 * identifier in the place of the start. */
enum {
    RX_L2CAP_SIZE = L2CAP_SIZE - H4_HANDLE,
    RX_CHANNEL = L2CAP_CHANNEL - H4_HANDLE,
    RX_L2CAP_PAYLOAD = ATT_OPCODE - H4_HANDLE,
    RX_ATT_START = RX_L2CAP_PAYLOAD + 1,
    RX_ATT_END = RX_ATT_START + 2,
    RX_ATT_TYPE = RX_ATT_END + 2,
    RX_ATT_FIND_VALUE = RX_ATT_TYPE + 2,
    RX_ATT_WRITE_VALUE = RX_L2CAP_PAYLOAD + sizeof(AttWriteHeader)
};

/* The size of the value of a write. It is negative if the packet is too short,
 * and only the low byte of the L2CAP length counts. */
static inline int att_write_length(const uint8_t *packet)
{
    return packet[RX_L2CAP_SIZE] - (int)sizeof(AttWriteHeader);
}

/* The longest replies are lists of characteristics: the size of an entry, and
 * then six entries of 7 bytes or two of 21. */
enum { ATT_TEMPLATE_CAPACITY = ATT_VALUE + 1 + 6 * 7 };
/* The ACL dispatcher lends the profile a scratch area for a short text
 * on reads, and one after the short reply for application data on writes. */
enum { ATT_TEXT_CAPACITY = 7, ATT_TRANSFER_SIZE = 16 };
enum { GATT_DECLARATION = 0x2803, CLIENT_CONFIGURATION = 0x2902 };

#define ATT_PACKET(size) LE_PACKET(ATT_CID, size)
#define ATT_REPLY(name, opcode, ...)                                                               \
    const uint8_t name[] = {ATT_PACKET(1 + sizeof((uint8_t[]){__VA_ARGS__})), opcode, __VA_ARGS__}

static inline void att_set_bearer(uint8_t *reply, AttBearer bearer)
{
    reply[H4_HANDLE] = bearer.handle[0];
    reply[H4_HANDLE + 1] = bearer.handle[1];
    reply[L2CAP_CHANNEL] = bearer.channel[0];
    reply[L2CAP_CHANNEL + 1] = bearer.channel[1];
}

/* The handle and the channel of the last request that arrived. */
AttBearer att_live_bearer(void);
/* Send a short template on the live channel. */
void att_send_fixed(const uint8_t *reply, unsigned size);
/* Copy a reply to buffer, which is on the stack of the caller, and send it. */
void att_send_reply(uint8_t *buffer, const uint8_t *reply, unsigned size, AttBearer bearer);
/* Send up to 244 bytes of an attribute. opcode is that of the reply. */
void att_send_value(uint8_t opcode, const uint8_t *value, uint8_t length, AttBearer bearer);

#endif
