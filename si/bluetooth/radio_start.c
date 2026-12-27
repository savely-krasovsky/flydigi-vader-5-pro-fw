/* BR23 RF and analog initialization share the SDK's .bt_rf_code.
 * The power-up sequence, PLL sweep, calibration and AGC table loading
 * form one radio_start entry point on this board. */
#pragma code_seg(".text.bt_rf_code")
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

/* The BR23 analog debug channel is disabled on this board. */
const uint8_t log_tag_const_d_Analog = 0;

static void radio_restore_offset(void)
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
    radio_config.oscillator_offset = record.offset;
    radio_config.calibrated = 1;
    if (radio_config.oscillator_offset < -LIMIT || radio_config.oscillator_offset > LIMIT)
        radio_config.oscillator_offset = 0;
}

static void radio_prepare(void)
{
    hci_init_version();
    CLOCK_CONTROL1 &= ~(3u << 14);
    CLOCK_CONTROL1 &= ~(3u << 18);
    CLOCK_CONTROL1 &= ~(3u << 20);
    delay(10 * radio_config.cycles_per_us);
    BT_CLOCK_CONTROL |= 0x80;
    BT_CLOCK_CONTROL = (BT_CLOCK_CONTROL & ~(31u << 16)) | (12u << 16);
    delay(10 * radio_config.cycles_per_us);
    BT_CLOCK_CONTROL |= 1;
    delay(10 * radio_config.cycles_per_us);
    BT_COMMON_CONTROL |= 1 << 10;
    BT_CONTROL |= 0xc0000000;
    delay(10 * radio_config.cycles_per_us);
    BT_COMMON_CONTROL = 0xffff;
    BT_COMMON_CONTROL &= ~0x302u;
    BT_CLOCK_ENABLE = 15;
    BT_CLOCK_ENABLE |= 0x1f0;
    radio_modem_start();
    radio_analog_enable(false);
    BT_RADIO_CONTROL |= 0x40;
    radio_modem_start();
    radio_analog_start();
    uint8_t bank = radio_scan_banks(2476);
    WIRELESS_ANALOG[11] = 0x6526 | ((bank & 127u) << 22);
    WIRELESS_ANALOG[12] = 0x019c0377;
    WIRELESS_ANALOG[13] = 0x255555;
    WIRELESS_ANALOG[9] |= 0x20;
    delay(150 * radio_config.cycles_per_us);
    WIRELESS_ANALOG[9] |= 0x80;
    radio_restore_offset();
}

static bool radio_restore_trim(RadioTrim *record)
{
    if ((uint8_t)records_read(RECORD_RADIO_TRIM, record, sizeof *record) != sizeof *record)
        return false;
    memcpy(&radio_trim, record, sizeof *record);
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
    unsigned classic = radio_config.classic_power;
    unsigned le = radio_config.le_power;
    /* Write both gain nibbles in a single read-modify-write after clearing the field. */
    unsigned power = (classic < 15 ? classic : 15) | ((le < 15 ? le : 15) << 4);
    WIRELESS_ANALOG[8] &= ~(0xffu << 11);
    WIRELESS_ANALOG[8] |= power << 11;
    radio_gain_start();
    /* Startup clears the gate again after the modem is enabled. */
    BT_RADIO_CONTROL &= ~0x40u;
    BT_CONTROL |= 0xc0000000;
    delay(10 * radio_config.cycles_per_us);
    if (radio_config.tx_rx_status) {
        BT_CLOCK_CONTROL |= 8;
        BT_CLOCK_CONTROL |= 16;
        GPIO_A->direction &= ~0x600u;
    }
}

static void radio_calibrate(RadioTrim *record)
{
    radio_measure_tx_dc();
    radio_measure_tx_iq();
    radio_measure_rx_dc();
    radio_measure_rx_iq();
    radio_analog_start();
    radio_apply_trim();
    radio_trim.crc = crc16(&radio_trim.tx_i, sizeof radio_trim - sizeof radio_trim.crc);
    memcpy(record, &radio_trim, sizeof *record);
    records_write(RECORD_RADIO_TRIM, record, sizeof *record);
}

void radio_start(void)
{
    RadioTrim record;
    radio_prepare();
    if (!radio_restore_trim(&record))
        radio_calibrate(&record);
    radio_run();
}
