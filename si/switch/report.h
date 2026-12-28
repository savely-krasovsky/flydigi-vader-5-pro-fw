#ifndef SI_SWITCH_REPORT_H
#define SI_SWITCH_REPORT_H

#include "input/reports.h"
#include "switch/calibration.h"
#include "switch/mcu.h"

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

void switch_send_standard(void);
void switch_send_extended(void);

extern const SwitchReport standard_report;

/* Ticks a report waits for room in the controller at most. */
enum { PACING_TIMEOUT = 30 };
/* The ID of the answers to the USB handshake. */
enum { HANDSHAKE_REPLY = 0x81 };

void hid_send_address(void);

#endif
