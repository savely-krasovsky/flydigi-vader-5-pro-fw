#ifndef SI_RADIO_ANALOG_H
#define SI_RADIO_ANALOG_H

#include <stdbool.h>

/* Registers of WIRELESS_ANALOG, and the fields in them whose purpose is known.
 * Every other number that goes to the analog part is a setting from the vendor's
 * library without documentation. */
enum {
    ANALOG_RX_TRIM = 1,
    ANALOG_POWER = 8,
    ANALOG_DETECTOR = 9,
    ANALOG_SCAN = 10,
    ANALOG_BANK = 11,
    ANALOG_TUNE = 12,
    ANALOG_ENABLE = 20,
    ANALOG_LOCK = 30,
};

/* ANALOG_RX_TRIM: a size and a sign for each half of the received signal. */
enum {
    RX_TRIM_MASK = 0xff,
    RX_TRIM_I_POSITIVE = 1 << 8,
    RX_TRIM_Q_SHIFT = 9,
    RX_TRIM_Q_POSITIVE = 1 << 17,
};

/* ANALOG_POWER */
enum {
    ANALOG_LDO_SHIFT = 2,
    ANALOG_BIAS_SHIFT = 6,
    ANALOG_CLASSIC_POWER_SHIFT = 11,
    ANALOG_LE_POWER_SHIFT = 15,
    ANALOG_TRIM_SHIFT = 13, /* six bits that the vendor command reads as the trim */
};

/* The lock detector of the PLL starts again when its enable bit is set. The scan
 * bit is set while the banks of the oscillator are tried one by one. */
enum { DETECTOR_ENABLE = 1 << 7, SCAN_ENABLE = 1 << 5, LOCK_SHIFT = 1 };
enum { BANK_SHIFT = 22, BANK_MASK = 127, TUNE_MASK = 0xff };

void radio_modem_start(void);
void radio_analog_enable(unsigned enable);
void radio_analog_start(void);
void radio_rx_trim_start(void);
void radio_test_power(bool enable);

#endif
