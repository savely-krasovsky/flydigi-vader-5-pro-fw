#include "bluetooth/radio_config.h"
#include "bluetooth/baseband.h"
#include "bluetooth/exchange.h"
#include "bluetooth/le_scheduler.h"
#include "driver/br23.h"
#include "driver/crc.h"
#include "storage/router.h"

RadioConfig radio_config = {
    .ldo = 3,
    .bias = 9,
    .divider_21 = 0x37,
    .divider_40 = 0x55,
    .divider_50 = 0x55,
};

/* Both radio modes select a pair of register words by power level. */
static const uint32_t power_table[RADIO_LEVELS] = {
    0x7022d9, 0x7022d9, 0x7022d9, 0x7022d9, 0x7022d9,
    0x7022d9, 0x7022d9, 0x7022d9, 0x7022d9, 0x7022d9,
};
static const uint32_t settings_table[RADIO_LEVELS] = {
    0xf007c2, 0xf00fc2, 0xf01fc2, 0xf03fc2, 0xf07fc2,
    0xf0ffc2, 0xf1ffc2, 0xf3ffc2, 0xf7ffc2, 0xffffc2,
};

void radio_set_clock(unsigned frequency)
{
    radio_config.cycles_per_us = frequency / 1000000;
    radio_config.pll_parameter = 10;
}

uint32_t radio_tx_power(unsigned level)
{
    return power_table[level < RADIO_LEVELS ? level : RADIO_LEVELS - 1];
}

uint32_t radio_tx_settings(unsigned level)
{
    return settings_table[level < RADIO_LEVELS ? level : RADIO_LEVELS - 1];
}

unsigned radio_set_power(RadioLink *link, bool relative, int level)
{
    enum { NORMAL, MINIMUM, MAXIMUM };
    if (relative)
        level += link->power;
    int8_t requested = level;
    link->power = requested;
    unsigned result = NORMAL;
    if (requested < 0) {
        link->power = 0;
        result = MINIMUM;
    } else if (requested >= RADIO_LEVELS) {
        link->power = RADIO_LEVELS - 1;
        result = MAXIMUM;
    }
    int limit = radio_config.maximum.classic;
    if (link->power >= limit) {
        link->power = limit;
        result = MAXIMUM;
    }
    link->frame->primary.tx_power = radio_tx_power(link->power);
    link->frame->primary.tx_settings = radio_tx_settings(link->power);
    return result;
}

void radio_set_fixed_power(void)
{
    radio_config.classic_power = 4;
    radio_config.le_power = 4;
}

void radio_set_max_power(void)
{
    radio_config.maximum = (RadioPower){.classic = 10, .page = 5, .inquiry = 8, .le = 9};
}

uint8_t radio_pll_bank(unsigned frequency)
{
    const uint8_t *limit = radio_config.bank_limit;
    for (unsigned i = 1; i <= 30; ++i)
        if (limit[i] > frequency)
            return limit[31] - (i - 1);
    return 0;
}

/* Record 110 carries a signed 32-bit correction after a CRC. Splitting
 * the value into halfwords keeps its two-byte alignment on flash. */
typedef struct {
    uint16_t crc, low, high;
} OscillatorRecord;

_Static_assert(sizeof(OscillatorRecord) == 6 && offsetof(OscillatorRecord, low) == 2,
               "Radio oscillator record");

uint8_t radio_calibrated(void)
{
    return radio_config.calibrated;
}

void radio_restore_offset(void)
{
    enum { LIMIT = 200 };
    OscillatorRecord record;
    radio_config.oscillator_offset = 0;
    radio_config.calibrated = 0;
    if ((uint8_t)records_read(RECORD_OSCILLATOR, &record, sizeof record) != sizeof record ||
        record.crc != crc16(&record.low, 4))
        return;

    /* Validation covers both halves, but only the low half enters the
     * range check. An out-of-range value still marks the radio calibrated. */
    int16_t offset = record.low;
    radio_config.calibrated = 1;
    if (offset >= -LIMIT && offset <= LIMIT)
        radio_config.oscillator_offset = offset;
}

void radio_adjust_offset(int delta)
{
    if (!radio_config.calibrated)
        radio_config.oscillator_offset += delta;
}

void radio_save_offset(void)
{
    if (!radio_config.calibrated) {
        int32_t offset = radio_config.oscillator_offset;
        OscillatorRecord record = {.low = offset, .high = (uint32_t)offset >> 16};
        record.crc = crc16(&record.low, 4);
        records_write(RECORD_OSCILLATOR, &record, sizeof record);
    }
}

void radio_frame_power(RadioFrame *frame, unsigned level)
{
    if (level >= RADIO_LEVELS)
        level = RADIO_LEVELS - 1;
    frame->primary.tx_power = radio_tx_power(level);
    frame->primary.tx_settings = radio_tx_settings(level);
}

unsigned radio_read_trim(void)
{
    return (WIRELESS_ANALOG[8] >> 13) & 63;
}

unsigned radio_next_slot(void)
{
    return le_next_slot();
}
