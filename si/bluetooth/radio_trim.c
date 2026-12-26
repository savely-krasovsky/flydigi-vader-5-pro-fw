#include "bluetooth/radio_trim.h"
#include "driver/br23.h"

RadioTrim radio_trim;

void radio_apply_trim(void)
{
    BT_MODEM->tx_dc &= ~0x3ffu;
    BT_MODEM->tx_dc |= radio_trim.tx_i & 0x3ff;
    BT_MODEM->tx_dc &= ~(0x3ffu << 10);
    BT_MODEM->tx_dc |= (radio_trim.tx_q & 0x3ff) << 10;
    BT_MODEM->tx_iq &= ~0xffu;
    BT_MODEM->tx_iq |= (uint8_t)radio_trim.tx_pu1;
    BT_MODEM->tx_iq &= ~0xff00u;
    BT_MODEM->tx_iq |= (uint8_t)radio_trim.tx_pu2 << 8;
    BT_MODEM->tx_iq &= ~0xff0000u;
    BT_MODEM->tx_iq |= (uint8_t)radio_trim.tx_ps3 << 16;
    WIRELESS_ANALOG[1] &= ~0xffu;
    WIRELESS_ANALOG[1] |= (uint8_t)radio_trim.rx_i;
    WIRELESS_ANALOG[1] &= ~(0xffu << 9);
    WIRELESS_ANALOG[1] |= (uint8_t)radio_trim.rx_q << 9;
    BT_MODEM->rx_iq &= ~0xffu;
    BT_MODEM->rx_iq |= (uint8_t)radio_trim.rx_pu2;
    BT_MODEM->rx_iq &= ~0xff00u;
    BT_MODEM->rx_iq |= (uint8_t)radio_trim.rx_ps3 << 8;
}
