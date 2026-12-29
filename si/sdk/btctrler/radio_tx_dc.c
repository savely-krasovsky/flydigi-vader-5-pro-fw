#include "sdk/btctrler/radio_tx_dc.h"
#include "sdk/btctrler/radio_analog.h"
#include "sdk/btctrler/radio_measure_port.h"
#include "sdk/btctrler/radio_trim.h"

enum { TX_DC_I_SHIFT = 0, SWEEP = 100, SETTLING = 5 };
enum { FINAL_I, FINAL_Q, INITIAL_I, INITIAL_Q };

/* Clear and load the selected ten-bit offset as separate register writes. */
#define TX_DC_WRITE(shift, value)                                                                  \
    do {                                                                                           \
        BT_MODEM->tx_dc &= ~(TX_DC_MASK << (shift));                                               \
        BT_MODEM->tx_dc |= ((value) & TX_DC_MASK) << (shift);                                      \
    } while (0)

static inline uint32_t measure_tx_energy(void)
{
    RADIO_MEASURE(&BT_CALIBRATION->tx, TX_START, SETTLING);
    uint32_t error;
    RADIO_READ_ENERGY(error, &BT_CALIBRATION->tx);
    return error;
}

void radio_measure_tx_dc(void)
{
    radio_rx_trim_start();
    measure_source(TX_DC);
    measure_control(TX_DC);
    RADIO_MEASURE(&BT_CALIBRATION->tx, TX_START, SETTLING);

    /* The first Q/I pair sets the operating point for the second. The
     * pass counter runs through zero, with an unsigned byte phase code
     * for selecting the trial and then committing its best offset. */
    int16_t value, offset = 0, in_phase = 0, quadrature = 0;
    uint32_t best = UINT32_MAX;
    for (int8_t pass = INITIAL_Q; pass >= FINAL_I; --pass) {
        for (value = -SWEEP; value < SWEEP; ++value) {
            switch ((uint8_t)pass) {
                case FINAL_I:
                case INITIAL_I:
                    TX_DC_WRITE(TX_DC_I_SHIFT, value);
                    break;
                case FINAL_Q:
                    TX_DC_WRITE(TX_DC_Q_SHIFT, value);
                    break;
                case INITIAL_Q:
                    TX_DC_WRITE(TX_DC_Q_SHIFT, value);
                    BT_MODEM->tx_dc &= ~TX_DC_MASK;
                    break;
                default:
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
                TX_DC_WRITE(TX_DC_I_SHIFT, offset);
                in_phase = offset;
                best = UINT32_MAX;
                break;
            case FINAL_Q:
            case INITIAL_Q:
                TX_DC_WRITE(TX_DC_Q_SHIFT, offset);
                quadrature = offset;
                best = UINT32_MAX;
                break;
            default:
                break;
        }
    }
    radio_trim.tx_i = in_phase;
    radio_trim.tx_q = quadrature;
    measure_stop(TX_DC);
}
