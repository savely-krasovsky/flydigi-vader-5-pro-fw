#ifndef SI_LMP_ROLE_RESULT_H
#define SI_LMP_ROLE_RESULT_H

#include "sdk/btctrler/baseband.h"

void lmp_role_result(RadioLink *link, int failed);
void lmp_role_timeout(void *context);

#endif
