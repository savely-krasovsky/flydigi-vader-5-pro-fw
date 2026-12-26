#ifndef SI_RADIO_ANALOG_H
#define SI_RADIO_ANALOG_H

#include <stdbool.h>

void radio_modem_start(void);
void radio_analog_enable(unsigned enable);
void radio_analog_start(void);
void radio_rx_trim_start(void);
void radio_test_power(bool enable);

#endif
