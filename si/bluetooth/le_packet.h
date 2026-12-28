#ifndef SI_LE_PACKET_H
#define SI_LE_PACKET_H

#include "bluetooth/hci.h"
#include "bluetooth/product.h"

enum { LE_SIGNALING = 5, SMP_CID = 6, UPDATE_REQUEST = 18, UPDATE_RESPONSE = 19 };

/* H4, ACL and L2CAP precede the ATT or SMP payload. Both host services
 * assemble short replies in a 50-byte buffer including the H4 type. */
enum { H4_HANDLE = 1, L2CAP_CHANNEL = 7, SMP_VALUE = 10, SHORT_REPLY = 50 };

/* H4 templates have a default handle. The host supplies the current
 * handle and channel before passing the ACL part to the transport. */
#define WORD(x)              ((x) & 0xff), ((x) >> 8)
#define LE_PACKET(cid, size) HCI_ACL, 0x4a, 0, WORD((size) + 4), WORD(size), WORD(cid)

/* The 16-byte product reply includes the H4 type of the adjacent LE
 * connection parameter response. Keep both in the same object. */
typedef struct {
    ProductLabel product;
    uint8_t accept_parameters[15];
} SerialLiterals;

_Static_assert(offsetof(SerialLiterals, accept_parameters) == 15 && sizeof(SerialLiterals) == 30,
               "product and LE parameter response");
extern const SerialLiterals serial_literals;

#endif
