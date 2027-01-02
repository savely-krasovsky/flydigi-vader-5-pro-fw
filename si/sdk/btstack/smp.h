#ifndef SI_SMP_H
#define SI_SMP_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t io, oob, authentication, key_size, initiator_keys, responder_keys;
} PairingFeatures;

typedef struct {
    uint8_t command;
    PairingFeatures features;
} PairingPacket;

typedef struct {
    uint8_t address[6], before_request[24];
    PairingPacket request, response;
    PairingFeatures local, peer;
    uint8_t before_key, temporary_key_set;
    uint8_t temporary_key[16], peer_random[16], peer_confirm[16];
    uint8_t local_random[16], local_confirm[16];
} SmpState;

_Static_assert(sizeof(PairingFeatures) == 6 && sizeof(PairingPacket) == 7, "SMP pairing PDU");
_Static_assert(sizeof(SmpState) == 138 && offsetof(SmpState, request) == 30 &&
                   offsetof(SmpState, response) == 37 && offsetof(SmpState, peer) == 50 &&
                   offsetof(SmpState, temporary_key_set) == 57 &&
                   offsetof(SmpState, temporary_key) == 58 &&
                   offsetof(SmpState, local_random) == 106,
               "SMP pairing state");

struct AclReplies;
void smp_receive(const uint8_t *pdu, struct AclReplies *replies);
/* Send a PDU of smp_packets.h. value replaces the sample in it, unless NULL. */
void smp_send(uint8_t *reply, const void *packet, unsigned size, const void *value);

#endif
