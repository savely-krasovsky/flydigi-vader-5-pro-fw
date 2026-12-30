#include "btctrler/radio_config.h"
#include "btctrler/controller_task.h"
#include "btctrler/le_scheduler.h"
#include "btctrler/radio_setup.h"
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

unsigned radio_next_slot(void)
{
    /* Classic tests availability against zero. The RF interface returns
     * the full lead time, including the held and inactive sentinels. */
    return le_next_slot();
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
