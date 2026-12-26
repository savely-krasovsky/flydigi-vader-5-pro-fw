#ifndef SI_SDK_CLASSIC_H
#define SI_SDK_CLASSIC_H

#include <stdint.h>

typedef struct {
    uint8_t response[4];
    uint8_t offset[12];
} LinkResponse;

_Static_assert(sizeof(LinkResponse) == 16, "SRES and ACO");

void classic_encryption_key(uint8_t key[16], uint8_t random[16], uint8_t offset[12], uint8_t length,
                            uint8_t output[16]);
void classic_authenticate(uint8_t address[6], uint8_t random[16], uint8_t key[16],
                          LinkResponse *result);
void classic_initialization_key(const uint8_t *pin, uint8_t random[16], uint8_t length,
                                uint8_t address[6], uint8_t output[16]);
void classic_combination_key(uint8_t address[6], uint8_t random[16], uint8_t output[16]);

#endif
