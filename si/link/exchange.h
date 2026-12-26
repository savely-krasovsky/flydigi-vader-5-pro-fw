#ifndef SI_EXCHANGE_H
#define SI_EXCHANGE_H

#include "link/frame.h"

void exchange_receive(const uint8_t sample[sizeof(MainSample)]);
FrameResult exchange_report(void);

#endif
