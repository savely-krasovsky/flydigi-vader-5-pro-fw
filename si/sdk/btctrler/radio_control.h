#ifndef SI_BLUETOOTH_RADIO_CONTROL_H
#define SI_BLUETOOTH_RADIO_CONTROL_H

#include "driver/br23.h"

/* BT_CONTROL */
enum {
    /* A page scan clears this bit and sets it again before it listens. Unknown. */
    CONTROL_PAGE_SCAN = 1 << 8,
    CONTROL_REQUEST_SLEEP = 1 << 10,
    CONTROL_FIXED_FREQUENCY = 1 << 16,
    CONTROL_TEST_TRANSMIT = 1 << 19,
    /* The vendor search sets this bit each time it starts to listen. Unknown. */
    CONTROL_SEARCH_LISTEN = 1 << 26,
    /* Only startup writes this one, together with CONTROL_UPDATE. Unknown. */
    CONTROL_BIT_30 = 1 << 30,
};
/* Written after a frame is suspended or changes its channel, and after sleep.
 * What the hardware does on it is not known. */
#define CONTROL_UPDATE (1u << 31)

/* BT_INTERRUPT_MASK, next to BT_DISCOVERY_ALARM */
enum { BT_TX_COMPLETE = 1 << 0, BT_RX_COMPLETE = 1 << 1 };

/* BT_TEST_PATTERN */
enum {
    PATTERN_ENABLE = 1 << 0,
    /* Cleared whenever the generator is turned on. Unknown. */
    PATTERN_BIT_1 = 1 << 1,
    PATTERN_SEARCH = 1 << 2,
};

/* BT_RADIO_CONTROL: set while the modem, the analog part or the gain table is set up. */
enum { RADIO_SETUP = 1 << 6 };

/* BT_MODEM_ENABLE */
enum {
    MODEM_RUN = 1 << 0,
    MODEM_CALIBRATE = 1 << 1,
    MODEM_MEASURE = 1 << 2,
    MODEM_CAPTURE = 1 << 4,
};

/* BtModem.modulation: zero sends a bare carrier. */
#define MODEM_MODULATION 0x80808080u

/* BT_MODEM_OFFSET and the filter of the modem, set during a calibration. */
enum { MODEM_OFFSET_CALIBRATE = 1 << 16, MODEM_FILTER_MEASURE = 1 << 11 };

/* BT_INQUIRY_BUFFER: receive an extended response at the offset in the low half. */
#define INQUIRY_BUFFER_ENABLE (1u << 31)

/* The vendor search keeps one channel and transmits without hopping. */
static inline void radio_search_leave(void)
{
    BT_TEST_PATTERN &= ~PATTERN_SEARCH;
    BT_CONTROL &= ~CONTROL_TEST_TRANSMIT;
    BT_CONTROL &= ~CONTROL_FIXED_FREQUENCY;
}

#endif
