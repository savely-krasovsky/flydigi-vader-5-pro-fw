#include "driver/ccm.h"
#include "driver/br23.h"
#include "kernel/fault.h"
#include "kernel/interrupt.h"

enum {
    LOAD_KEY = 1 << 4,
    KEY_BUSY = 1 << 5,
    HEADER_PRESENT = 1 << 11,
    ENCRYPT = 1 << 16,
    DECRYPT = 1 << 18,
    ACKNOWLEDGE = 1 << 30,
    COMPLETE = 1u << 31,
};

static uint32_t input_word(const uint8_t *p)
{
    return (uint32_t)p[3] << 24 | p[2] << 16 | p[1] << 8 | p[0];
}

void ccm_transfer(const uint8_t key[16], const uint8_t nonce[13], const uint8_t *header,
                  unsigned header_size, uint8_t *plain, unsigned length, uint8_t *cipher,
                  uint8_t result[16], unsigned mic_length, CcmDirection direction)
{
    critical_enter();
    AES->length = length;
    for (unsigned i = 0; i < 16; i += 4)
        AES->key = input_word(key + i);
    AES->control = LOAD_KEY;
    if (header_size == 1) {
        AES->control |= HEADER_PRESENT;
    } else if (!header_size) {
        AES->control &= ~HEADER_PRESENT;
    } else {
        cpu_assert_debug();
        for (;;) {
        }
    }
    while (AES->control & KEY_BUSY) {
    }
    AES->mic_length = mic_length;
    for (unsigned i = 0; i < 12; i += 4)
        AES->nonce = input_word(nonce + i);
    AES->nonce = nonce[12];
    AES->header = *header;

    if (direction) {
        AES->source = (uintptr_t)cipher;
        AES->destination = (uintptr_t)plain;
        AES->control |= DECRYPT;
    } else {
        AES->source = (uintptr_t)plain;
        AES->destination = (uintptr_t)cipher;
        AES->control |= ENCRYPT;
    }
    while (!(AES->control & COMPLETE)) {
    }
    AES->control |= ACKNOWLEDGE;
    for (unsigned i = 0; i < 4; ++i) {
        result[4 * i] = AES->tag[i] >> 24;
        result[4 * i + 1] = AES->tag[i] >> 16;
        result[4 * i + 2] = AES->tag[i] >> 8;
        result[4 * i + 3] = AES->tag[i];
    }
    interrupt_unlock();
}
