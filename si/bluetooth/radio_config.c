#include "bluetooth/radio_config.h"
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

void radio_set_clock(unsigned frequency)
{
    radio_config.cycles_per_us = frequency / 1000000;
    radio_config.pll_parameter = 10;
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

uint8_t radio_pll_bank(uint8_t frequency)
{
    const uint8_t *limit = radio_config.bank_limit;
    for (unsigned i = 1; i <= 30; ++i)
        if (limit[i] > frequency)
            return limit[31] - (i - 1);
    return 0;
}

/* Record 110 has no padding between the CRC and the signed 32-bit correction. */
typedef struct {
    uint16_t crc;
    int32_t offset;
} __attribute__((packed)) OscillatorRecord;

_Static_assert(sizeof(OscillatorRecord) == 6 && offsetof(OscillatorRecord, offset) == 2,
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
        record.crc != crc16(&record.offset, sizeof record.offset))
        return;

    /* Validation covers both halves, but only the low half enters the
     * range check. An out-of-range value still marks the radio calibrated. */
    int16_t offset = record.offset;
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
        OscillatorRecord record;
        record.offset = radio_config.oscillator_offset;
        record.crc = crc16(&record.offset, sizeof record.offset);
        records_write(RECORD_OSCILLATOR, &record, sizeof record);
    }
}

unsigned radio_read_trim(void)
{
    return (WIRELESS_ANALOG[8] >> 13) & 63;
}

unsigned radio_next_slot(void)
{
    return le_next_slot();
}
