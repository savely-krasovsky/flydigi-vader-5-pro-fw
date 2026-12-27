#pragma code_seg(".text.bt_rf_code")
#include "bluetooth/agc.h"
#include "driver/br23.h"
#include "driver/delay.h"

/* The gain controller accepts two writes per entry, low word first.
 * The first part of its RAM holds groups of eight signed six-bit steps.
 * The remaining positions select an analog gain and a digital offset. */
typedef struct {
    uint32_t low, high;
} GainEntry;

_Static_assert(sizeof(GainEntry) == 8, "AGC memory word");

#define STEP(x) ((x) & 63u)
#define STEPS(a, b, c, d, e, f, g, h)                                                              \
    {STEP(a) | STEP(b) << 6 | STEP(c) << 12 | STEP(d) << 18 | STEP(e) << 24 | STEP(f) << 30,       \
     STEP(f) >> 2 | STEP(g) << 4 | STEP(h) << 10}
#define FLAT(x)             STEPS(x, x, x, x, x, x, x, x)
#define GAIN(level, offset) {0x1c000000 | (level) << 16 | (offset), 0}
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

_Static_assert(sizeof gain_program == 64 * sizeof(GainEntry), "BR23 gain table");

void radio_gain_start(void)
{
    BT_RADIO_CONTROL |= 0x40;
    BT_AGC->address = 0;
    for (int i = 63; i >= 0; --i) {
        GainEntry entry = gain_program[i];
        BT_AGC->data = entry.low;
        BT_AGC->data = entry.high;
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
