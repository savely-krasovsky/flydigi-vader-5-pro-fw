#include "btctrler/radio_config.h"
#include "btctrler/controller_task.h"
#include "btctrler/le_scheduler.h"
#include "btctrler/radio_analog.h"
#include "btctrler/radio_setup.h"
#include "driver/br23.h"
#include "driver/clock.h"
#include "driver/crc.h"
#include "storage/router.h"
#include "system/syscfg_id.h"

void radio_set_clock(unsigned frequency)
{
    bt_pll_para(board_clocks.crystal_hz, frequency, 0, 0);
}

/* The power levels index the tables in radio_frame.c. */
void radio_set_max_power(void)
{
    bt_max_pwr_set(10, 5, 8, 9);
}

uint8_t radio_pll_bank(uint8_t frequency)
{
    const uint8_t *limit = rf.bank_limit;
    for (unsigned i = 1; i < RADIO_BANK_LIMITS; ++i)
        if (limit[i] > frequency)
            return rf.first_bank - (i - 1);
    return 0;
}

unsigned radio_read_trim(void)
{
    return (WIRELESS_ANALOG[ANALOG_POWER] >> ANALOG_TRIM_SHIFT) & 63;
}

unsigned radio_next_slot(void)
{
    /* Classic tests availability against zero. The RF interface returns
     * the full lead time, including the held and inactive sentinels. */
    return le_next_slot();
}

/* The LE and Classic vendor commands share this RF calibration group. */
uint8_t radio_calibrated(void)
{
    return rf.calibrated;
}

void radio_save_offset(void)
{
    if (!rf.calibrated) {
        OscillatorRecord record;
        record.offset = rf.oscillator_offset;
        record.crc = crc16(&record.offset, sizeof record.offset);
        records_write(CFG_BT_FRE_OFFSET, &record, sizeof record);
    }
}

void radio_adjust_offset(int delta)
{
    if (!rf.calibrated)
        rf.oscillator_offset = (int16_t)(rf.oscillator_offset + delta);
}
