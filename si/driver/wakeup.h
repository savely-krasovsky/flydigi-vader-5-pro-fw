#ifndef SI_WAKEUP_H
#define SI_WAKEUP_H

#include <stdint.h>

void wake_clear(unsigned index);
void wake_enable(unsigned index);
void wake_disable_charger(void);

#endif
