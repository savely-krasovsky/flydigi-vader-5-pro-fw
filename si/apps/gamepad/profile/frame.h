#ifndef SI_PROFILE_FRAME_H
#define SI_PROFILE_FRAME_H

#include "apps/gamepad/profile/report.h"

void flashplay_frame(FlashplayInput *input);

void flashplay_reset(void);

/* The phone writes commands to the Flashplay attribute. The caller lends
 * the workspace for a product reply. */
void flashplay_command(const uint8_t *value, unsigned length,
                       uint8_t serial[FLASHPLAY_SERIAL_SIZE]);

#endif
