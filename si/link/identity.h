#ifndef SI_IDENTITY_H
#define SI_IDENTITY_H

#include "base/wire.h"

enum { SI_VERSION = 0x3605, MAIN_FALLBACK = 0x7121 };

uint8_t identity_model(void);
void identity_receive(const Frame *frame);

const uint8_t *main_serial(void);
uint16_t main_version(void);

#endif
