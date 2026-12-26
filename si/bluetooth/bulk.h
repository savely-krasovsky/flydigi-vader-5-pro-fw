#ifndef SI_BLUETOOTH_BULK_H
#define SI_BLUETOOTH_BULK_H

#include "base/list.h"
#include <stdint.h>
#include <stddef.h>

enum { BR_EDR_LINKS = 2 };

typedef struct {
    uint8_t flags, type, control, reserved;
    uint8_t sequence, status, packet_type, channel;
    uint16_t length, offset;
    ListHead queue;
    uint32_t context;
    uint8_t data[];
} TransmitPacket;

typedef struct {
    ListHead queue;
    uint8_t header[7], link;
    uint8_t metadata[16];
    uint8_t data[];
} ReceivePacket;

_Static_assert(sizeof(TransmitPacket) == 24 && offsetof(TransmitPacket, length) == 8 &&
                   offsetof(TransmitPacket, queue) == 12,
               "BR/EDR transmit header");
_Static_assert(sizeof(ReceivePacket) == 32 && offsetof(ReceivePacket, link) == 15,
               "BR/EDR receive header");

void bulk_start(void);
void *bt_malloc(unsigned size);
void bt_free(void *data);
void lmp_dump(void);
void *lmp_malloc(unsigned size);
void lmp_free(void *data);
TransmitPacket *transmit_alloc(unsigned size);
void transmit_shrink(TransmitPacket *packet, unsigned length);
void transmit_release(TransmitPacket *packet);
ReceivePacket *receive_alloc(unsigned link, unsigned size);
void receive_release(ReceivePacket *packet);
void receive_enqueue(ListHead *queue, ReceivePacket *packet);
void receive_limit(int link, uint8_t percent);
unsigned receive_available(unsigned link, unsigned size);

#endif
