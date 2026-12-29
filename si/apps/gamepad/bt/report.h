#ifndef SI_GAMEPAD_BT_REPORT_H
#define SI_GAMEPAD_BT_REPORT_H

#include <stdint.h>

/* Send the Xbox Home button separately from the regular input report. */
void hid_send_status(uint8_t status);

/* Wait between two input reports, as the host has asked. */
void report_delay(void);

/* Send an input report, unless the controller still holds too many. */
void report_send(void);

#endif
