#include "sdk/classic.h"

/* Provide out-of-line definitions for users of the Classic SDK interface. */
extern void classic_encryption_key(uint8_t key[16], uint8_t random[16], uint8_t offset[12],
                                   uint8_t length, uint8_t output[16]);
extern void classic_authenticate(uint8_t address[6], uint8_t random[16], uint8_t key[16],
                                 LinkResponse *result);
extern void classic_initialization_key(const uint8_t *pin, uint8_t random[16], uint8_t length,
                                       uint8_t address[6], uint8_t output[16]);
extern void classic_combination_key(uint8_t address[6], uint8_t random[16], uint8_t output[16]);
