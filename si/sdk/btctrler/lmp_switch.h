#ifndef SI_LMP_SWITCH_H
#define SI_LMP_SWITCH_H

#include "sdk/btctrler/lmp.h"

void lmp_switch_prepare(void *context);
void lmp_switch_schedule(void *context);
void lmp_switch_begin(void *context);

#endif
