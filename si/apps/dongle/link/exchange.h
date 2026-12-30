#ifndef SI_EXCHANGE_H
#define SI_EXCHANGE_H

#include "link/frame.h"

/* Forget the sample when the bus starts. */
void exchange_start(void);
void exchange_receive(const uint8_t sample[sizeof(MainSample)]);
FrameResult exchange_report(void);

/* The last sample of Main. The SPI interrupt can replace it at any time. */
const volatile MainSample *main_sample(void);

#endif
