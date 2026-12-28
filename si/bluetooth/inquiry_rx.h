#ifndef SI_INQUIRY_RX_H
#define SI_INQUIRY_RX_H

#include "bluetooth/baseband.h"

void inquiry_received(RadioFrame *frame, unsigned status, unsigned header);
void inquiry_timeout(void);

#endif
