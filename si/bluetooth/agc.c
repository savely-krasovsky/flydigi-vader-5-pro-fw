#pragma code_seg(".text.bt_rf_code")
#include "bluetooth/agc.h"
#include "driver/br23.h"
#include "driver/delay.h"

/* The first part of AGC RAM holds groups of eight signed six-bit steps.
 * The remaining positions select an analog gain and a digital offset. */
enum { GAIN_ENTRIES = 64 };

/* The sixth step crosses the word boundary. The little-endian
 * AGC port consumes each row as two consecutive writes. */
typedef union {
    uint64_t encoded;
    struct {
        uint32_t low, high;
    };
} GainEntry;

#define STEP(x) ((uint64_t)(x) & 63u)
#define STEPS(a, b, c, d, e, f, g, h)                                                              \
    {.encoded = STEP(a) | STEP(b) << 6 | STEP(c) << 12 | STEP(d) << 18 | STEP(e) << 24 |           \
                STEP(f) << 30 | STEP(g) << 36 | STEP(h) << 42}
#define FLAT(x)             STEPS(x, x, x, x, x, x, x, x)
#define GAIN(level, offset) {.encoded = 0x1c000000 | (level) << 16 | (offset)}
#define LIMIT               GAIN(43, 0x4fa0)

static const GainEntry gain_program[] = {
    STEPS(31, 0, 0, 0, 0, 0, 0, 0),
    STEPS(-32, 31, 0, 0, 0, 0, 0, 0),
    STEPS(0, -32, -1, -1, -1, -1, -1, -1),
    STEPS(7, 8, 8, 9, 9, 10, 10, 11),
    STEPS(3, 4, 4, 5, 5, 6, 6, 7),
    STEPS(0, 1, 1, 1, 2, 2, 2, 3),
    STEPS(-2, -2, -1, 0, 0, 0, 0, 0),
    STEPS(-7, -6, -6, -5, -5, -4, -4, -3),
    STEPS(-11, -10, -10, -9, -9, -8, -8, -7),
    STEPS(-15, -14, -14, -13, -13, -12, -12, -11),
    FLAT(8),
    FLAT(8),
    FLAT(8),
    FLAT(8),
    FLAT(8),
    STEPS(5, 5, 5, 5, 5, 5, 8, 8),
    STEPS(1, 2, 0, 2, 2, 2, 5, 5),
    STEPS(0, 0, 0, 0, 0, 0, 0, 1),
    FLAT(29),
    FLAT(29),
    FLAT(29),
    FLAT(29),
    STEPS(2, 3, 4, 5, 6, 7, 29, 29),
    STEPS(2, 3, 4, 5, 6, 7, 0, 1),
    STEPS(3, 4, 5, 5, 6, 7, 0, 1),
    STEPS(0, 0, 0, 0, 0, 0, 1, 2),
    FLAT(5),
    FLAT(5),
    FLAT(5),
    FLAT(5),
    FLAT(5),
    STEPS(2, 2, 2, 2, 2, 2, 5, 5),
    FLAT(2),
    STEPS(0, 0, 0, 0, 1, 2, 2, 2),
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    LIMIT,
    GAIN(42, 0x4fa0),
    GAIN(41, 0x4fa0),
    GAIN(40, 0x4fa0),
    GAIN(39, 0x4fa3),
    GAIN(38, 0x4ea5),
    GAIN(37, 0x4da7),
    GAIN(36, 0x4ca9),
    GAIN(35, 0x4bab),
    GAIN(34, 0x4aad),
    GAIN(33, 0x49af),
    GAIN(32, 0x48b1),
};

_Static_assert(sizeof(GainEntry) == 8, "BR23 AGC row");
_Static_assert(sizeof gain_program == GAIN_ENTRIES * sizeof(GainEntry), "BR23 gain table");

void radio_gain_start(uint8_t classic, uint8_t le)
{
    /* Saturate the two power fields independently. The second register
     * update must present both nibbles to the analog block at once. */
    if (classic > 15)
        classic = 15;
    if (le > 15)
        le = 15;
    unsigned power = (classic << 11) | (le << 15);
    WIRELESS_ANALOG[8] &= ~(0xffu << 11);
    WIRELESS_ANALOG[8] |= power;

    BT_RADIO_CONTROL |= 0x40;
    BT_AGC->address = 0;
    /* Rows are streamed in descending order. The two data strobes
     * for a row are consecutive, with the low word first. Keep the byte
     * offset and the address of the same row live together, as BR23 uses
     * indexed addressing for the low word and row-relative for the high. */
    const uint8_t *program = (const uint8_t *)&gain_program;
    for (size_t offset = sizeof gain_program - sizeof(GainEntry); offset != -sizeof(GainEntry);
         offset -= sizeof(GainEntry)) {
        const GainEntry *row = (const GainEntry *)(program + offset);
        __asm__ volatile("" : "+r"(offset) : "r"(row));
        const GainEntry *indexed = (const GainEntry *)(program + offset);
        BT_AGC->data = indexed->low;
        BT_AGC->data = row->high;
    }
    BT_MODEM->divider &= 0x3fffffff;
    BT_MODEM->divider |= 0x80000000;
    BT_AGC->control = 0xf0088;
    BT_AGC->threshold = 0x1872e014;
    BT_AGC->attack = 0x1872e055;
    BT_AGC->release = 0x1872e000;
    BT_AGC->limit = 0;
    BT_AGC->offset = 0;
    delay(100);
    BT_AGC->control |= 1;
    BT_RADIO_CONTROL &= ~0x40u;
    BT_MODEM_ENABLE |= 1;
}
