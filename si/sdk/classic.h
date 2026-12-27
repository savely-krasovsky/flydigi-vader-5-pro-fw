#ifndef SI_SDK_CLASSIC_H
#define SI_SDK_CLASSIC_H

#include <stdint.h>

typedef struct {
    uint8_t response[4];
    uint8_t offset[12];
} LinkResponse;

_Static_assert(sizeof(LinkResponse) == 16, "SRES and ACO");

/* These symbols are exported by the BR23 controller archive. Keep the SDK's
 * argument order at the boundary with its Bluetooth Classic implementation. */
extern void function_E3(uint8_t *key, uint8_t *random, uint8_t *offset, uint8_t length,
                        uint8_t *output);
extern void function_E1(uint8_t *address, uint8_t *random, uint8_t *key, uint8_t *output);
extern void function_E22(const uint8_t *pin, uint8_t *random, uint8_t length, uint8_t *address,
                         uint8_t *output);
extern void function_E21(uint8_t *address, uint8_t *random, uint8_t *output);

inline void classic_encryption_key(uint8_t key[16], uint8_t random[16], uint8_t offset[12],
                                   uint8_t length, uint8_t output[16])
{
    function_E3(key, random, offset, length, output);
}

inline void classic_authenticate(uint8_t address[6], uint8_t random[16], uint8_t key[16],
                                 LinkResponse *result)
{
    function_E1(address, random, key, (uint8_t *)result);
}

inline void classic_initialization_key(const uint8_t *pin, uint8_t random[16], uint8_t length,
                                       uint8_t address[6], uint8_t output[16])
{
    function_E22(pin, random, length, address, output);
}

inline void classic_combination_key(uint8_t address[6], uint8_t random[16], uint8_t output[16])
{
    function_E21(address, random, output);
}

#endif
