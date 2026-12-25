#ifndef SI_IDENTITY_H
#define SI_IDENTITY_H

#include "base/wire.h"

uint8_t identity_model(void);
void identity_receive(const Frame *frame);

#endif
