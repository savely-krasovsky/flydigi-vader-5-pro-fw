#ifndef SI_ATT_PACKET_H
#define SI_ATT_PACKET_H

#include "bluetooth/att.h"
#include "bluetooth/le_packet.h"

enum { ATT_CID = 4, ATT_READ_CAPACITY = 255 };
enum { ACL_SIZE = 3, L2CAP_SIZE = 5, ATT_OPCODE = 9, ATT_VALUE = 10 };

/* Incoming ACL packets start at the handle, without the H4 type. The
 * receiver uses only the low byte of the L2CAP length, even for a short
 * write whose payload length becomes negative. */
enum {
    RX_L2CAP_SIZE = L2CAP_SIZE - H4_HANDLE,
    RX_L2CAP_PAYLOAD = ATT_OPCODE - H4_HANDLE,
    RX_ATT_WRITE_VALUE = RX_L2CAP_PAYLOAD + sizeof(AttWriteHeader)
};

static inline __attribute__((always_inline)) int att_write_length(const uint8_t *packet)
{
    return packet[RX_L2CAP_SIZE] - (int)sizeof(AttWriteHeader);
}

/* A Read By Type reply holds a one-byte row length and either six
 * seven-byte declarations or two 21-byte declarations after the opcode.
 * Its last three bytes extend beyond the ordinary 50-byte H4 workspace. */
enum { ATT_TEMPLATE_CAPACITY = ATT_VALUE + 1 + 6 * 7 };
enum { GATT_DECLARATION = 0x2803, CLIENT_CONFIGURATION = 0x2902 };

#define ATT_PACKET(size) LE_PACKET(ATT_CID, size)
#define SERIAL_UUID(id)                                                                            \
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3, 0xb5, id, 0, 0x40, 0x6e

#define ATT_REPLY(name, opcode, ...)                                                               \
    const uint8_t name[] = {ATT_PACKET(1 + sizeof((uint8_t[]){__VA_ARGS__})), opcode,              \
                            __VA_ARGS__};                                                          \
    _Static_assert(sizeof name == sizeof catalog.name, "ATT catalog entry")

static inline __attribute__((always_inline)) void att_set_bearer(uint8_t *reply, AttBearer bearer)
{
    reply[H4_HANDLE] = bearer.handle[0];
    reply[H4_HANDLE + 1] = bearer.handle[1];
    reply[L2CAP_CHANNEL] = bearer.channel[0];
    reply[L2CAP_CHANNEL + 1] = bearer.channel[1];
}

/* Copy a complete H4 object, then set its connection and channel. Some
 * replies sample the bearer at this point, after preparing the payload. */
#define ATT_LOAD_REPLY(buffer, source, bearer)                                                     \
    do {                                                                                           \
        _Static_assert(sizeof(source) <= sizeof(buffer), "ATT reply capacity");                    \
        const uint8_t *bytes = (const uint8_t *)&(source);                                         \
        for (unsigned i = 0; i < sizeof(source); i++)                                              \
            (buffer)[i] = bytes[i];                                                                \
        att_set_bearer((buffer), (bearer));                                                        \
    } while (0)

#define ATT_SEND_REPLY(buffer, source, bearer)                                                     \
    do {                                                                                           \
        ATT_LOAD_REPLY(buffer, source, bearer);                                                    \
        hci_send_acl((buffer) + 1, sizeof(source) - 1);                                            \
    } while (0)

enum { ATT_VERSION_LENGTH = 7 };

typedef struct {
    uint8_t header[10];
    char text[ATT_VERSION_LENGTH];
} VersionReply;

#endif
