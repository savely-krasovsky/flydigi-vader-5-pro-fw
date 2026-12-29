#ifndef SI_CHARGER_DETECT_H
#define SI_CHARGER_DETECT_H

#include <stdbool.h>

void charger_sample_input(void *argument);
void charger_sample_full(void *argument);

bool charger_online(void);
bool charger_input_present(void);
bool charger_active(void);

void wake_disable_charger(void);

#endif
