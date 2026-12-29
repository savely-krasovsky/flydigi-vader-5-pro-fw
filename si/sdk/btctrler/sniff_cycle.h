#ifndef SI_SNIFF_CYCLE_H
#define SI_SNIFF_CYCLE_H

#include "sdk/btctrler/lmp.h"

void sniff_exit(LmpConnection *connection);
void sniff_request_exit(LmpConnection *connection);

void sniff_sleep(void *context);

#endif
