#include "bluetooth/radio_config.h"
#include "driver/crc.h"
#include "storage/router.h"

/* The LE and Classic vendor commands share this RF calibration group. */
#pragma code_seg(".text.classic_rf_code.offset")
uint8_t radio_calibrated(void)
{
    return radio_config.calibrated;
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

void radio_adjust_offset(int delta)
{
    if (!radio_config.calibrated)
        radio_config.oscillator_offset += delta;
}
