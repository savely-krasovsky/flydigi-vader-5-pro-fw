/* The block cipher and the pairing functions against the examples of their
 * specifications. */
#include "sdk/btstack/aes128.h"
#include "sdk/btstack/le_session.h"
#include "sdk/btstack/smp.h"
#include "sdk/btstack/smp_block.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { ADDRESS_SIZE = 6, RANDOM_ADDRESS = 1 };

LeSession le_session;

static void check_aes(void)
{
    /* FIPS 197, appendices B and C.1. */
    static const struct {
        uint8_t key[SMP_BLOCK_SIZE], input[SMP_BLOCK_SIZE], output[SMP_BLOCK_SIZE];
    } examples[] = {
        {{0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6, 0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f,
          0x3c},
         {0x32, 0x43, 0xf6, 0xa8, 0x88, 0x5a, 0x30, 0x8d, 0x31, 0x31, 0x98, 0xa2, 0xe0, 0x37, 0x07,
          0x34},
         {0x39, 0x25, 0x84, 0x1d, 0x02, 0xdc, 0x09, 0xfb, 0xdc, 0x11, 0x85, 0x97, 0x19, 0x6a, 0x0b,
          0x32}},
        {{0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e,
          0x0f},
         {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee,
          0xff},
         {0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30, 0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5,
          0x5a}},
    };
    for (unsigned i = 0; i < sizeof examples / sizeof *examples; ++i) {
        Aes128 context;
        uint8_t output[SMP_BLOCK_SIZE];
        assert(aes128_init(&context, examples[i].key));
        assert(aes128_encrypt(output, examples[i].input, &context));
        assert(!memcmp(output, examples[i].output, sizeof output));
    }
}

/* The specification writes numbers with the most significant octet first,
 * and the packets carry them the other way round. */
static void load(uint8_t *field, const uint8_t *number, unsigned size)
{
    for (unsigned i = 0; i < size; ++i)
        field[i] = number[size - 1 - i];
}

static void expect_number(const uint8_t *field, const uint8_t number[SMP_BLOCK_SIZE])
{
    uint8_t expected[SMP_BLOCK_SIZE];
    load(expected, number, sizeof expected);
    assert(!memcmp(field, expected, sizeof expected));
}

static void check_confirm(void)
{
    /* Core specification, Vol 3, Part H, 2.2.3, with an all-zero key. */
    static const uint8_t random[SMP_BLOCK_SIZE] = {0x57, 0x83, 0xd5, 0x21, 0x56, 0xad, 0x6f, 0x0e,
                                                   0x63, 0x88, 0x27, 0x4e, 0xc6, 0x70, 0x2e, 0xe0};
    static const uint8_t request[] = {0x07, 0x07, 0x10, 0x00, 0x00, 0x01, 0x01};
    static const uint8_t response[] = {0x05, 0x00, 0x08, 0x00, 0x00, 0x03, 0x02};
    static const uint8_t initiator[ADDRESS_SIZE] = {0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6};
    static const uint8_t responder[ADDRESS_SIZE] = {0xb1, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6};
    static const uint8_t expected[SMP_BLOCK_SIZE] = {0x1e, 0x1e, 0x3f, 0xef, 0x87, 0x89,
                                                     0x88, 0xea, 0xd2, 0xa7, 0x4d, 0xc5,
                                                     0xbe, 0xf1, 0x3b, 0x86};
    memset(&le_session, 0, sizeof le_session);
    load((uint8_t *)&le_session.smp.request, request, sizeof request);
    load((uint8_t *)&le_session.smp.response, response, sizeof response);
    load(le_session.smp.address, initiator, ADDRESS_SIZE);
    load(le_session.address, responder, ADDRESS_SIZE);

    uint8_t value[SMP_BLOCK_SIZE], confirm[SMP_BLOCK_SIZE];
    load(value, random, sizeof value);
    assert(smp_confirm(value, RANDOM_ADDRESS, confirm) == 0);
    expect_number(confirm, expected);

    /* The random number stays for the comparison that follows. */
    expect_number(value, random);
}

static void check_short_term_key(void)
{
    /* The halves of both random numbers that s1 of 2.2.4 puts together. */
    static const uint8_t halves[SMP_BLOCK_SIZE] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
                                                   0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff, 0x00};
    static const uint8_t expected[SMP_BLOCK_SIZE] = {0x9a, 0x1f, 0xe1, 0xf0, 0xe8, 0xb0,
                                                     0xf4, 0x9b, 0x5b, 0x42, 0x16, 0xae,
                                                     0x79, 0x6d, 0xa0, 0x62};
    memset(&le_session, 0, sizeof le_session);
    uint8_t input[SMP_BLOCK_SIZE], key[SMP_BLOCK_SIZE];
    load(input, halves, sizeof input);
    assert(smp_encrypt(input, key) == 0);
    expect_number(key, expected);
}

int main(void)
{
    check_aes();
    check_confirm();
    check_short_term_key();
    puts("LE pairing matches the examples of the specifications");
}
