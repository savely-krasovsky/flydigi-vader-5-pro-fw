#ifndef SI_RADIO_START_H
#define SI_RADIO_START_H

#include <stdint.h>

/* The switch of the debug messages, which the log macros look up by this name. */
extern const uint8_t log_tag_const_d_Analog;

void radio_start(void);

#endif
