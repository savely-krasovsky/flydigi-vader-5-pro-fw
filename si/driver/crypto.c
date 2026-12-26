#include "driver/crypto.h"
#include "driver/br23.h"
#include "system/interrupt.h"

enum { START = 1, BUSY = 1 << 2, LOAD_KEY = 1 << 4, KEY_BUSY = 1 << 5 };

static uint32_t big_endian(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

/* The single-block port shifts the high word first. The result registers
 * already have the little-endian order used by HCI LE Encrypt. */
void aes_encrypt_block(const uint8_t key[16], const uint8_t input[16], uint8_t output[16])
{
    critical_enter();
    for (int i = 12; i >= 0; i -= 4)
        AES->key = big_endian(key + i);
    AES->control = LOAD_KEY;
    while (AES->control & KEY_BUSY) {
    }
    for (int i = 12; i >= 0; i -= 4)
        AES->input = big_endian(input + i);
    AES->control = START;
    while (AES->control & BUSY) {
    }
    for (unsigned i = 0; i < 4; ++i) {
        output[4 * i] = AES->block[i];
        output[4 * i + 1] = AES->block[i] >> 8;
        output[4 * i + 2] = AES->block[i] >> 16;
        output[4 * i + 3] = AES->block[i] >> 24;
    }
    interrupt_unlock();
}

void random_bytes(uint8_t *data, unsigned length)
{
    while (length--)
        *data++ = RANDOM_NUMBER;
}
