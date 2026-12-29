#ifndef SI_SWITCH_REPORT_H
#define SI_SWITCH_REPORT_H

#include "apps/gamepad/input/reports.h"
#include "apps/gamepad/switch/calibration.h"
#include "apps/gamepad/switch/mcu.h"
#include "apps/gamepad/switch/session.h"

/* HID uses the same packet capacity for a standard input and a reply. */
enum { SWITCH_PACKET_CAPACITY = 100 };
/* The handle and the size, which the ACL size does not count. */
enum { SWITCH_ACL_HEADER = 4 };
/* The output reports of the console. */
enum { SWITCH_COMMAND = 0x01, SWITCH_VIBRATION = 0x10, SWITCH_MCU_REQUEST = 0x11 };
enum { SWITCH_STANDARD = 0x30, SWITCH_EXTENDED = 0x31, SWITCH_SIMPLE = 0x3f };

typedef struct {
    uint8_t id, timestamp, battery;
    SwitchState input;
    uint8_t vibration;
    uint8_t motion[36];
} SwitchReport;

_Static_assert(sizeof(SwitchReport) == 49 && offsetof(SwitchReport, motion) == 13,
               "Switch standard input");

/* Send the standard report and make it the report of the session. */
void switch_send_input(SwitchSession *session);
void switch_send_extended(const SwitchSession *session);

extern const SwitchReport standard_report;

/* Ticks a report waits for room in the controller at most. */
enum { PACING_TIMEOUT = 30 };
/* The ID of the answers to the USB handshake. */
enum { HANDSHAKE_REPLY = 0x81 };

/* Answer the first request of the USB handshake. */
void switch_send_address(SwitchSession *session);

#endif
