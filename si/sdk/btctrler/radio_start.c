#include "btctrler/radio_start.h"
#include "btctrler/agc.h"
#include "btctrler/capabilities.h"
#include "btctrler/radio_analog.h"
#include "btctrler/radio_config.h"
#include "btctrler/radio_control.h"
#include "btctrler/radio_dc.h"
#include "btctrler/radio_pll.h"
#include "btctrler/radio_rx_iq.h"
#include "btctrler/radio_scan.h"
#include "btctrler/radio_trim.h"
#include "btctrler/radio_tx_dc.h"
#include "btctrler/radio_tx_iq.h"
#include "driver/br23.h"
#include "driver/crc.h"
#include "driver/delay.h"
#include "storage/router.h"
#include "system/syscfg_id.h"
#include <string.h>

/* Zero turns the messages off. */
const uint8_t log_tag_const_d_Analog = 0;

static void radio_restore_offset(void)
{
    enum { LIMIT = 200 };
    OscillatorRecord record;
    radio_config.oscillator_offset = 0;
    radio_config.calibrated = 0;
    if ((uint8_t)records_read(CFG_BT_FRE_OFFSET, &record, sizeof record) != sizeof record ||
        record.crc != crc16(&record.offset, sizeof record.offset))
        return;

    /* Validation covers both halves, but only the low half enters the
     * range check. An out-of-range value still marks the radio calibrated. */
    radio_config.oscillator_offset = (int16_t)record.offset;
    radio_config.calibrated = 1;
    if (radio_config.oscillator_offset < -LIMIT || radio_config.oscillator_offset > LIMIT)
        radio_config.oscillator_offset = 0;
}

/* The channel that the radio is calibrated on. */
enum { CALIBRATION_MHZ = 2476 };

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
    BT_CONTROL |= CONTROL_UPDATE | CONTROL_BIT_30;
    delay(10 * radio_config.cycles_per_us);
    BT_COMMON_CONTROL = 0xffff;
    BT_COMMON_CONTROL &= ~0x302u;
    BT_CLOCK_ENABLE = 15;
    BT_CLOCK_ENABLE |= 0x1f0;
    radio_modem_start();
    radio_analog_enable(false);
    BT_RADIO_CONTROL |= RADIO_SETUP;
    radio_modem_start();
    radio_analog_start();
    uint8_t bank = radio_scan_banks(CALIBRATION_MHZ);
    WIRELESS_ANALOG[ANALOG_BANK] = 0x6526 | (((unsigned)bank & BANK_MASK) << BANK_SHIFT);
    WIRELESS_ANALOG[ANALOG_TUNE] = 0x019c0377;
    WIRELESS_ANALOG[13] = 0x255555;
    WIRELESS_ANALOG[ANALOG_DETECTOR] |= 0x20;
    delay(150 * radio_config.cycles_per_us);
    WIRELESS_ANALOG[ANALOG_DETECTOR] |= DETECTOR_ENABLE;
    radio_restore_offset();
}

/* SI stores its radio trim at 93. Earphone 0.2.1 assigns CFG_BT_TRIM_INFO to 94. */
enum { RECORD_RADIO_TRIM = 93 };

static bool radio_restore_trim(uint8_t *record)
{
    if ((uint8_t)records_read(RECORD_RADIO_TRIM, record, sizeof radio_trim) != sizeof radio_trim)
        return false;
    memcpy(&radio_trim, record, sizeof radio_trim);
    if (radio_trim.crc != crc16(&radio_trim.tx_i, sizeof radio_trim - sizeof radio_trim.crc))
        return false;
    radio_apply_trim();
    return true;
}

static void radio_run(void)
{
    WIRELESS_ANALOG[ANALOG_BANK] &= ~(1u << 10);
    radio_analog_enable(true);
    radio_pll_start();
    radio_gain_start(radio_config.cap_l, radio_config.cap_r);
    BT_RADIO_CONTROL &= ~RADIO_SETUP;
    BT_CONTROL |= CONTROL_UPDATE | CONTROL_BIT_30;
    delay(10 * radio_config.cycles_per_us);
    if (radio_config.tx_rx_status) {
        BT_CLOCK_CONTROL |= 8;
        BT_CLOCK_CONTROL |= 16;
        GPIO_A->direction &= ~0x600u;
    }
}

static void radio_calibrate(uint8_t *record)
{
    radio_measure_tx_dc();
    radio_measure_tx_iq();
    radio_measure_rx_dc();
    radio_measure_rx_iq();
    radio_analog_start();
    radio_apply_trim();
    radio_trim.crc = crc16(&radio_trim.tx_i, sizeof radio_trim - sizeof radio_trim.crc);
    memcpy(record, &radio_trim, sizeof radio_trim);
    records_write(RECORD_RADIO_TRIM, record, sizeof radio_trim);
}

void radio_start(void)
{
    /* The controller reserves 22 bytes for the calibration transfer.
     * Only the 20-byte RadioTrim, including its CRC, reaches storage. */
    uint8_t record[22];
    radio_prepare();
    if (!radio_restore_trim(record))
        radio_calibrate(record);
    radio_run();
}
