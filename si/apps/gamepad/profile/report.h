#ifndef SI_PROFILE_REPORT_H
#define SI_PROFILE_REPORT_H

#include "apps/gamepad/profile/mapping.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t buttons;
    uint8_t axes[4], triggers[2];
    int16_t gyro_x, gyro_y;
    uint16_t battery;
} FlashplayInput;

_Static_assert(sizeof(FlashplayInput) == 16 && offsetof(FlashplayInput, gyro_x) == 10 &&
                   offsetof(FlashplayInput, battery) == 14,
               "Flashplay input");

enum { FLASHPLAY_SERIAL_SIZE = 16 };

enum { FEEDBACK_BINDINGS = 3, FEEDBACK_PRESS = 0, FEEDBACK_HELD = 1 };

typedef struct {
    uint8_t source, mode, level, duration, motor;
} FeedbackBinding;

typedef struct {
    uint8_t enabled;
    FeedbackBinding bindings[FEEDBACK_BINDINGS];
} FeedbackProfile;

_Static_assert(sizeof(FeedbackProfile) == 16 && sizeof(FeedbackBinding) == 5, "feedback bindings");

enum { OUTPUT_TOUCH, OUTPUT_ALTERNATING, OUTPUT_DIRECT, OUTPUT_PAUSED };
enum { TOUCH_REPORT_SIZE = 16, CONTACTS_PER_REPORT = 3, FLASHPLAY_PENDING_LIMIT = 5 };

/* The last byte belongs to the local workspace. Only the first 16 are sent. */
typedef struct {
    Contact contacts[CONTACTS_PER_REPORT];
    uint8_t count, reserved;
} TouchReport;

_Static_assert(sizeof(Contact) == 5 && offsetof(Contact, x_low) == 1 &&
                   offsetof(Contact, y_low) == 3 && offsetof(TouchReport, count) == 15 &&
                   offsetof(TouchReport, reserved) == TOUCH_REPORT_SIZE &&
                   sizeof(TouchReport) == 17,
               "touch report");

enum {
    FLASHPLAY_READ_IDENTITY = 0xa5,
    FLASHPLAY_SET_MODE = 0xac,
    /* Selectors, the second byte of a command. */
    IDENTITY_VERSION = 1,
    IDENTITY_SERIAL = 0xa0,
    FLASHPLAY_STATUS = 0xc0
};

/* What Flashplay remembers besides the mapper. */
typedef struct {
    uint8_t mapping_mode;
    uint16_t idle;
    FlashplayInput input;
    FeedbackProfile feedback;
    uint8_t length;
    uint8_t mailbox[100];
    volatile uint32_t feedback_buttons;
} FlashplayState;

void flashplay_status(Mapper *mapper, FlashplayState *flashplay, const uint8_t *id, uint8_t level,
                      uint8_t major, uint8_t minor);
void flashplay_output(Mapper *mapper, Mapping *mapping, FlashplayState *flashplay,
                      TouchReport *report);
void flashplay_send(FlashplayState *flashplay, const uint8_t *data, unsigned length);
void flashplay_send_direct(Mapper *mapper, FlashplayState *flashplay);

extern const uint8_t profile_serial_reply[16];

#endif
