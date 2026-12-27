#include "bluetooth/smp_packets.h"

const FeatureResponse pairing_features = {
    .header = {LE_PACKET(SMP_CID, sizeof(PairingPacket))},
    .response = {
        PAIRING_RESPONSE,
        {.io = 3, .authentication = 1, .key_size = 16, .initiator_keys = 3, .responder_keys = 3}}};

/* Each variable-length template uses a prefix of the same sample value.
 * The sender replaces every octet of that field before passing it to HCI. */
#define SAMPLE_ADDRESS    0x1b, 0xf7, 0x9b, 0xed, 0x36, 0xe8, 0x7c
#define SAMPLE_IDENTIFIER SAMPLE_ADDRESS, 0x00, 0x7d, 0x2e
#define SAMPLE_BLOCK      SAMPLE_IDENTIFIER, 0x2f, 0x89, 0x78, 0x5c, 0xeb, 0x22

const uint8_t smp_address_reply[] = {LE_PACKET(SMP_CID, 8), IDENTITY_ADDRESS_INFORMATION,
                                     SAMPLE_ADDRESS};
const uint8_t smp_central_reply[] = {LE_PACKET(SMP_CID, 11), CENTRAL_IDENTIFICATION,
                                     SAMPLE_IDENTIFIER};
const uint8_t smp_identity_reply[] = {LE_PACKET(SMP_CID, 17), IDENTITY_INFORMATION, SAMPLE_BLOCK};
const uint8_t smp_encryption_reply[] = {LE_PACKET(SMP_CID, 17), ENCRYPTION_INFORMATION,
                                        SAMPLE_BLOCK};
const uint8_t smp_random_reply[] = {LE_PACKET(SMP_CID, 17), PAIRING_RANDOM, SAMPLE_BLOCK};
const uint8_t smp_confirm_reply[] = {LE_PACKET(SMP_CID, 17), PAIRING_CONFIRM, SAMPLE_BLOCK};

_Static_assert(sizeof(smp_address_reply) == SMP_VALUE + 7 &&
                   sizeof(smp_central_reply) == SMP_VALUE + 10 &&
                   sizeof(smp_identity_reply) == SMP_VALUE + 16 &&
                   sizeof(smp_encryption_reply) == SMP_VALUE + 16 &&
                   sizeof(smp_random_reply) == SMP_VALUE + 16 &&
                   sizeof(smp_confirm_reply) == SMP_VALUE + 16,
               "SMP variable fields");
