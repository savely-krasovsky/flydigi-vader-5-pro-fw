#include "bluetooth/exchange.h"

void radio_link_enable(RadioFrame *frame, unsigned bank, uint8_t enable)
{
    enum { ENABLE = 1 << 14 };
    uint16_t control = frame->link_control[bank];
    frame->link_control[bank] = enable == 0 ? control & ~ENABLE : control | ENABLE;
}

void radio_enable_rx(RadioFrame *frame, unsigned bank)
{
    if (!bank)
        frame->rx_control[0] &= ~1u;
    else
        frame->rx_control[1] &= ~1u;
    radio_link_enable(frame, bank, true);
}
