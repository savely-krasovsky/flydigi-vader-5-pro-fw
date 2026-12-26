#ifndef SI_RTC_GPIO_H
#define SI_RTC_GPIO_H

#include <stdbool.h>

void rtc_digital(unsigned pin, bool enable);
void rtc_pullup(unsigned pin, bool enable);
void rtc_pulldown_disable(unsigned pin);
void rtc_input(unsigned pin);
void rtc_trigger_low(void);

#endif
