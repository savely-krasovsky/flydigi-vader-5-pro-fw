#pragma code_seg(".text.bt_rf_code")
#include "bluetooth/radio_measure.h"
#include "bluetooth/radio_analog.h"
#include "bluetooth/radio_measure_port.h"
#include "bluetooth/radio_trim.h"

enum { DC_MASK = 0x3ff, I_SHIFT = 0, Q_SHIFT = 10 };
enum { FINAL_I, FINAL_Q, INITIAL_I, INITIAL_Q };

/* Clear and load the selected ten-bit offset as separate register writes. */
#define TX_DC_WRITE(shift, value)                                                                  \
    do {                                                                                           \
        BT_MODEM->tx_dc &= ~(DC_MASK << (shift));                                                  \
        BT_MODEM->tx_dc |= ((value) & DC_MASK) << (shift);                                         \
    } while (0)

static inline uint32_t measure_tx_energy(void)
{
    RADIO_MEASURE(&BT_CALIBRATION->tx, TX_START, 5);
    uint32_t error;
    RADIO_READ_ENERGY(error, &BT_CALIBRATION->tx);
    return error;
}

void radio_measure_tx_dc(void)
{
    radio_rx_trim_start();
    measure_source(TX_DC);
    measure_control(TX_DC);
    RADIO_MEASURE(&BT_CALIBRATION->tx, TX_START, 5);

    /* The first Q/I pair sets the operating point for the second. The
     * pass counter runs through zero, with an unsigned byte phase code
     * for selecting the trial and then committing its best offset. */
    uint32_t best = UINT32_MAX;
    int16_t value, offset = 0, in_phase = 0, quadrature = 0;
    for (int8_t pass = INITIAL_Q; pass >= FINAL_I; --pass) {
        for (value = -100; value < 100; ++value) {
            switch ((uint8_t)pass) {
                case FINAL_I:
                case INITIAL_I:
                    TX_DC_WRITE(I_SHIFT, value);
                    break;
                case FINAL_Q:
                    TX_DC_WRITE(Q_SHIFT, value);
                    break;
                case INITIAL_Q:
                    TX_DC_WRITE(Q_SHIFT, value);
                    BT_MODEM->tx_dc &= ~DC_MASK;
                    break;
            }
            uint32_t error = measure_tx_energy();
            if (error < best) {
                best = error;
                offset = value;
            }
        }

        switch ((uint8_t)pass) {
            case INITIAL_I:
            case FINAL_I:
                TX_DC_WRITE(I_SHIFT, offset);
                in_phase = offset;
                best = UINT32_MAX;
                break;
            case FINAL_Q:
            case INITIAL_Q:
                TX_DC_WRITE(Q_SHIFT, offset);
                quadrature = offset;
                best = UINT32_MAX;
                break;
        }
    }
    radio_trim.tx_i = in_phase;
    radio_trim.tx_q = quadrature;
    measure_stop(TX_DC);
}
