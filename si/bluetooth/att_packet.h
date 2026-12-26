#ifndef SI_ATT_PACKET_H
#define SI_ATT_PACKET_H

#include "bluetooth/att.h"
#include "bluetooth/hci.h"

enum { ATT_CID = 4, ATT_TEMPLATE_CAPACITY = 64 };
enum { GATT_DECLARATION = 0x2803, CLIENT_CONFIGURATION = 0x2902 };

/* H4 templates have a default handle. The host supplies the current
 * handle and channel before passing the ACL part to the transport. */
#define WORD(x)              ((x) & 0xff), ((x) >> 8)
#define LE_PACKET(cid, size) HCI_ACL, 0x4a, 0, WORD((size) + 4), WORD(size), WORD(cid)
#define ATT_PACKET(size)     LE_PACKET(ATT_CID, size)
#define SERIAL_UUID(id)                                                                            \
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3, 0xb5, id, 0, 0x40, 0x6e

#define ATT_REPLY(name, opcode, ...)                                                               \
    static const uint8_t name[] = {ATT_PACKET(1 + sizeof((uint8_t[]){__VA_ARGS__})), opcode,       \
                                   __VA_ARGS__};                                                   \
    _Static_assert(sizeof name <= ATT_TEMPLATE_CAPACITY, "ATT template capacity")

void att_send_template(const uint8_t *packet);

#endif
