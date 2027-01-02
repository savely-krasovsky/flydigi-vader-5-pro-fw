#ifndef SI_LE_PACKET_H
#define SI_LE_PACKET_H

#include "btstack/bluetooth.h"

enum { LE_SIGNALING = 5, SMP_CID = 6, UPDATE_REQUEST = 18, UPDATE_RESPONSE = 19 };

/* Offsets in a packet to send, which begins with its H4 type. SHORT_REPLY is
 * the size of the buffer for all but the longest replies. */
enum { L2CAP_HEADER = 4 };
enum { H4_HANDLE = 1, L2CAP_CHANNEL = 7, SMP_VALUE = 10, SHORT_REPLY = 50 };

/* The start of a packet to send. The host replaces the handle and the channel
 * with those of the request. */
#define WORD(x)              ((x) & 0xff), ((x) >> 8)
#define LE_PACKET(cid, size) HCI_ACL_DATA_PACKET, 0x4a, 0, WORD((size) + 4), WORD(size), WORD(cid)

#endif
