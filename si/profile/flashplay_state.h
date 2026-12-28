#ifndef SI_PROFILE_FLASHPLAY_STATE_H
#define SI_PROFILE_FLASHPLAY_STATE_H

#include "profile/report.h"
#include <stdint.h>

typedef struct {
    uint8_t mapping_mode;
    uint16_t idle;
    FlashplayInput input;
    FeedbackProfile feedback;
    uint8_t length;
    uint8_t mailbox[100];
    volatile uint32_t feedback_buttons;
} FlashplayState;

extern FlashplayState flashplay_state;

#endif
