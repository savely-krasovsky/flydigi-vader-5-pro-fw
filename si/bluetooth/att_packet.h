#ifndef SI_ATT_PACKET_H
#define SI_ATT_PACKET_H

#include "bluetooth/att.h"
#include "bluetooth/le_packet.h"

enum { ATT_CID = 4, ATT_READ_CAPACITY = 255 };
enum { ACL_SIZE = 3, L2CAP_SIZE = 5, ATT_OPCODE = 9, ATT_VALUE = 10 };
/* A Read By Type reply holds a one-byte row length and either six
 * seven-byte declarations or two 21-byte declarations after the opcode.
 * Its last three bytes extend beyond the ordinary 50-byte H4 workspace. */
enum { ATT_TEMPLATE_CAPACITY = ATT_VALUE + 1 + 6 * 7 };
enum { GATT_DECLARATION = 0x2803, CLIENT_CONFIGURATION = 0x2902 };

#define ATT_PACKET(size) LE_PACKET(ATT_CID, size)
#define SERIAL_UUID(id)                                                                            \
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3, 0xb5, id, 0, 0x40, 0x6e

#define ATT_REPLY_BYTES(opcode, ...)                                                               \
    {ATT_PACKET(1 + sizeof((uint8_t[]){__VA_ARGS__})), opcode, __VA_ARGS__}
#define ATT_REPLY(name, opcode, ...)                                                               \
    static const uint8_t name[] = ATT_REPLY_BYTES(opcode, __VA_ARGS__);                            \
    _Static_assert(sizeof name <= ATT_TEMPLATE_CAPACITY, "ATT template capacity")

static inline void att_set_bearer(uint8_t *reply, AttBearer bearer)
{
    reply[H4_HANDLE] = bearer.handle[0];
    reply[H4_HANDLE + 1] = bearer.handle[1];
    reply[L2CAP_CHANNEL] = bearer.channel[0];
    reply[L2CAP_CHANNEL + 1] = bearer.channel[1];
}

AttBearer att_current_bearer(void);
void att_send_packet(const uint8_t *packet, AttBearer bearer);
/* As for Read Blob, up to 244 data octets followed by a readable spare octet. */
void att_read_value(const uint8_t *value, uint8_t length, AttBearer bearer);
void att_send_template(const uint8_t *packet);

typedef struct {
    uint8_t header[10];
    char text[7];
} VersionReply;

#endif
