#ifndef SI_SWITCH_REPORT_H
#define SI_SWITCH_REPORT_H

#include "switch/calibration.h"
#include "switch/mcu.h"

/* HID uses the same packet capacity for a standard input and a reply. */
enum { SWITCH_PACKET_CAPACITY = 100 };
enum { SWITCH_STANDARD = 0x30, SWITCH_EXTENDED = 0x31, SWITCH_SIMPLE = 0x3f };

typedef struct {
    uint8_t right, shared, left;
    StickPair left_stick, right_stick;
} SwitchState;

typedef struct {
    uint8_t id, timestamp, battery;
    SwitchState input;
    uint8_t vibration;
    uint8_t motion[36];
} SwitchReport;

_Static_assert(sizeof(SwitchState) == 9 && offsetof(SwitchState, left_stick) == 3, "Switch state");
_Static_assert(sizeof(SwitchReport) == 49 && offsetof(SwitchReport, motion) == 13,
               "Switch standard input");

void switch_send_standard(void);
void switch_send_extended(void);

extern const SwitchReport standard_report;

void switch_usb_output(const uint8_t *report);
void hid_send_address(void);

#endif
