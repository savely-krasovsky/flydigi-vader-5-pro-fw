#include "sdk/btctrler/radio_trim.h"
#include "sdk/btctrler/radio_analog.h"
#include "driver/br23.h"

RadioTrim radio_trim;

void radio_apply_trim(void)
{
    BT_MODEM->tx_dc &= ~TX_DC_MASK;
    BT_MODEM->tx_dc |= radio_trim.tx_i & TX_DC_MASK;
    BT_MODEM->tx_dc &= ~(TX_DC_MASK << TX_DC_Q_SHIFT);
    BT_MODEM->tx_dc |= (radio_trim.tx_q & TX_DC_MASK) << TX_DC_Q_SHIFT;
    BT_MODEM->tx_iq &= ~IQ_MASK;
    BT_MODEM->tx_iq |= (uint8_t)radio_trim.tx_pu1;
    BT_MODEM->tx_iq &= ~(IQ_MASK << TX_IQ_PU2_SHIFT);
    BT_MODEM->tx_iq |= (uint8_t)radio_trim.tx_pu2 << TX_IQ_PU2_SHIFT;
    BT_MODEM->tx_iq &= ~(IQ_MASK << TX_IQ_PS3_SHIFT);
    BT_MODEM->tx_iq |= (uint8_t)radio_trim.tx_ps3 << TX_IQ_PS3_SHIFT;
    WIRELESS_ANALOG[ANALOG_RX_TRIM] &= ~RX_TRIM_MASK;
    WIRELESS_ANALOG[ANALOG_RX_TRIM] |= (uint8_t)radio_trim.rx_i;
    WIRELESS_ANALOG[ANALOG_RX_TRIM] &= ~(RX_TRIM_MASK << RX_TRIM_Q_SHIFT);
    WIRELESS_ANALOG[ANALOG_RX_TRIM] |= (uint8_t)radio_trim.rx_q << RX_TRIM_Q_SHIFT;
    BT_MODEM->rx_iq &= ~IQ_MASK;
    BT_MODEM->rx_iq |= (uint8_t)radio_trim.rx_pu2;
    BT_MODEM->rx_iq &= ~(IQ_MASK << RX_IQ_PS3_SHIFT);
    BT_MODEM->rx_iq |= (uint8_t)radio_trim.rx_ps3 << RX_IQ_PS3_SHIFT;
}
