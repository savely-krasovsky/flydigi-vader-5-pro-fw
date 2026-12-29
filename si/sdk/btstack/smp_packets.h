#ifndef SI_BLUETOOTH_SMP_PACKETS_H
#define SI_BLUETOOTH_SMP_PACKETS_H

#include "include_lib/btstack/le_packet.h"
#include "sdk/btstack/smp.h"

enum {
    PAIRING_REQUEST = 1,
    PAIRING_RESPONSE,
    PAIRING_CONFIRM,
    PAIRING_RANDOM,
    ENCRYPTION_INFORMATION = 6,
    CENTRAL_IDENTIFICATION,
    IDENTITY_INFORMATION,
    IDENTITY_ADDRESS_INFORMATION
};

typedef struct {
    uint8_t header[9];
    PairingPacket response;
} FeatureResponse;

_Static_assert(sizeof(FeatureResponse) == 16 && offsetof(FeatureResponse, response) == 9,
               "SMP feature response");

extern const uint8_t smp_random_reply[SMP_VALUE + 16];
extern const uint8_t smp_confirm_reply[SMP_VALUE + 16];

extern const uint8_t smp_address_reply[17];
extern const uint8_t smp_central_reply[20];
extern const uint8_t smp_identity_reply[26];
extern const uint8_t smp_encryption_reply[26];

#endif
