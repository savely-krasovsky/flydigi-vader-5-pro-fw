#ifndef SI_RADIO_START_H
#define SI_RADIO_START_H

#include <stdbool.h>

void radio_prepare(void);
bool radio_restore_trim(void);
void radio_run(void);

#endif
