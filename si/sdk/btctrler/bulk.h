#ifndef SI_BLUETOOTH_BULK_H
#define SI_BLUETOOTH_BULK_H

#include "base/list.h"
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

enum { BR_EDR_LINKS = 2 };
enum { ACL_CONTINUATION = 1, ACL_START, ACL_CONTROL };

/* encryption_before and encryption_after. The radio takes the two switches from
 * them if ENCRYPT_CHANGE is set. */
enum { ENCRYPT_TX = 1 << 0, ENCRYPT_RX = 1 << 1, ENCRYPT_CHANGE = 1 << 2 };

/* Bits of TransmitPacket.actions */
enum {
    LMP_POWER = 1 << 0,
    LMP_TEST = 1 << 1,
    LMP_UNSNIFF = 1 << 2,
    LMP_PAUSE = 1 << 3,
    LMP_AFH = 1 << 4,
    LMP_ACTIONS = LMP_POWER | LMP_TEST | LMP_UNSNIFF | LMP_PAUSE | LMP_AFH,
};

enum { L2CAP_HEADER = 4 };

typedef struct {
    uint8_t encryption_before, encryption_after, event_before, event_after;
    uint8_t max_slots_after, actions, llid, packet_type;
    uint16_t length, offset;
    ListHead queue;
    uint32_t payload_header;
    uint8_t data[];
} TransmitPacket;

typedef struct {
    ListHead queue;
    uint16_t length;
    uint8_t llid, discard, hold, sent, audio, link;
    uint8_t tws_flags, reserved;
    uint16_t offset;
    uint32_t clock, tws_sequence;
    uint8_t hci[4];
    uint8_t data[];
} ReceivePacket;

_Static_assert(sizeof(TransmitPacket) == 24 && offsetof(TransmitPacket, event_after) == 3 &&
                   offsetof(TransmitPacket, llid) == 6 && offsetof(TransmitPacket, offset) == 10 &&
                   offsetof(TransmitPacket, length) == 8 && offsetof(TransmitPacket, queue) == 12,
               "BR/EDR transmit header");
_Static_assert(sizeof(ReceivePacket) == 32 && offsetof(ReceivePacket, queue) == 0 &&
                   offsetof(ReceivePacket, length) == 8 && offsetof(ReceivePacket, link) == 15 &&
                   offsetof(ReceivePacket, tws_flags) == 16 &&
                   offsetof(ReceivePacket, offset) == 18 && offsetof(ReceivePacket, clock) == 20 &&
                   offsetof(ReceivePacket, tws_sequence) == 24 &&
                   offsetof(ReceivePacket, hci) == 28 && offsetof(ReceivePacket, data) == 32,
               "BR/EDR receive header");

/* TX packets embed their queue link after the fragment descriptor. */
#define TRANSMIT_FROM_QUEUE(item)                                                                  \
    ((TransmitPacket *)((uint8_t *)(item) - offsetof(TransmitPacket, queue)))

void bulk_start(void);
void *bt_malloc(unsigned size);
void bt_free(void *data);
TransmitPacket *transmit_front(ListHead *queue);
TransmitPacket *transmit_alloc(unsigned size);
void transmit_shrink(TransmitPacket *packet, unsigned length);
void transmit_release(TransmitPacket *packet);
ReceivePacket *receive_alloc(unsigned link, unsigned size);
void receive_release(ReceivePacket *packet);
void receive_enqueue(ListHead *queue, ReceivePacket *packet);
void receive_limit(int link, uint8_t percent);
unsigned receive_capacity(unsigned size);
unsigned receive_available(unsigned link, unsigned size);

void lmp_format_packet(TransmitPacket *packet, const char *format, va_list args);

#endif
