#ifndef SI_PROFILE_REPORT_H
#define SI_PROFILE_REPORT_H

#include "profile/mapping.h"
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

enum { TOUCH_REPORT_SIZE = 16, CONTACTS_PER_REPORT = 3 };

/* The last byte belongs to the local workspace. Only the first 16 are sent. */
typedef struct {
    Contact contacts[CONTACTS_PER_REPORT];
    uint8_t count, reserved;
} TouchReport;

_Static_assert(sizeof(Contact) == 5 && offsetof(TouchReport, count) == 15 &&
                   offsetof(TouchReport, reserved) == TOUCH_REPORT_SIZE &&
                   sizeof(TouchReport) == 17,
               "touch report");

unsigned flashplay_contacts(TouchReport *report, unsigned filter);

void flashplay_send(const uint8_t *data, unsigned length);
void flashplay_send_direct(void);
void flashplay_send_touch(const uint8_t *report);

#endif
