#include "bluetooth/rx_banks.h"

void radio_link_enable(RadioFrame *frame, unsigned bank, uint8_t enable)
{
    enum { ENABLE = 1 << 14 };
    volatile uint16_t *word = radio_bank_word(frame->link_control, bank);
    uint16_t control = *word;
    *word = enable == 0 ? control & ~ENABLE : control | ENABLE;
}

void radio_enable_rx(RadioFrame *frame, unsigned bank)
{
    if (!bank)
        frame->rx_control[0] &= ~1u;
    else
        frame->rx_control[1] &= ~1u;
    radio_link_enable(frame, bank, true);
}
