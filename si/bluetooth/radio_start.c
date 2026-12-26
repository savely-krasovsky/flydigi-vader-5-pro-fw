#include "bluetooth/radio_start.h"
#include "bluetooth/agc.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/radio_analog.h"
#include "bluetooth/radio_config.h"
#include "bluetooth/radio_pll.h"
#include "bluetooth/radio_dc.h"
#include "bluetooth/radio_measure.h"
#include "bluetooth/radio_scan.h"
#include "bluetooth/radio_trim.h"
#include "driver/br23.h"
#include "driver/crc.h"
#include "driver/delay.h"
#include "storage/router.h"
#include <string.h>

static void radio_settle(void)
{
    delay(10 * radio_config.cycles_per_us);
}

static void radio_prepare(void)
{
    hci_init_version();
    CLOCK_CONTROL1 &= ~(3u << 14);
    CLOCK_CONTROL1 &= ~(3u << 18);
    CLOCK_CONTROL1 &= ~(3u << 20);
    radio_settle();
    BT_CLOCK_CONTROL |= 0x80;
    BT_CLOCK_CONTROL = (BT_CLOCK_CONTROL & ~(31u << 16)) | (12u << 16);
    radio_settle();
    BT_CLOCK_CONTROL |= 1;
    radio_settle();
    BT_COMMON_CONTROL |= 1 << 10;
    BT_CONTROL |= 0xc0000000;
    radio_settle();
    BT_COMMON_CONTROL = 0xffff;
    BT_COMMON_CONTROL &= ~0x302u;
    BT_CLOCK_ENABLE = 15;
    BT_CLOCK_ENABLE |= 0x1f0;
    radio_modem_start();
    radio_analog_enable(false);
    BT_RADIO_CONTROL |= 0x40;
    radio_modem_start();
    radio_analog_start();
    radio_scan_banks();
    radio_restore_offset();
}

static bool radio_restore_trim(void)
{
    RadioTrim record;
    if ((uint8_t)records_read(RECORD_RADIO_TRIM, &record, sizeof record) != sizeof record)
        return false;
    memcpy(&radio_trim, &record, sizeof record);
    if (radio_trim.crc != crc16(&radio_trim.tx_i, sizeof radio_trim - sizeof radio_trim.crc))
        return false;
    radio_apply_trim();
    return true;
}

static void radio_run(void)
{
    WIRELESS_ANALOG[11] &= ~(1u << 10);
    radio_analog_enable(true);
    radio_pll_start();
    unsigned le = radio_config.le_power;
    unsigned classic = radio_config.classic_power;
    WIRELESS_ANALOG[8] &= ~(0xffu << 11);
    WIRELESS_ANALOG[8] |= ((classic < 15 ? classic : 15) << 11) | ((le < 15 ? le : 15) << 15);
    BT_RADIO_CONTROL |= 0x40;
    radio_gain_start();
    BT_RADIO_CONTROL &= ~0x40u;
    BT_MODEM_ENABLE |= 1;
    BT_RADIO_CONTROL &= ~0x40u;
    BT_CONTROL |= 0xc0000000;
    radio_settle();
    if (radio_config.tx_rx_status) {
        BT_CLOCK_CONTROL |= 8;
        BT_CLOCK_CONTROL |= 16;
        GPIO_A->direction &= ~0x600u;
    }
}

static void radio_calibrate(void)
{
    radio_measure_tx_dc();
    radio_measure_tx_iq();
    radio_measure_rx_dc();
    radio_measure_rx_iq();
    radio_analog_start();
    radio_apply_trim();
    radio_trim.crc = crc16(&radio_trim.tx_i, sizeof radio_trim - sizeof radio_trim.crc);
    RadioTrim record;
    memcpy(&record, &radio_trim, sizeof record);
    records_write(RECORD_RADIO_TRIM, &record, sizeof record);
}

void radio_start(void)
{
    radio_prepare();
    if (!radio_restore_trim())
        radio_calibrate();
    radio_run();
}
