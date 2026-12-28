#ifndef SI_CONTROL_BLUETOOTH_REPORT_H
#define SI_CONTROL_BLUETOOTH_REPORT_H

/* Wait between two input reports, as the host has asked. */
void report_delay(void);

/* Send an input report, unless the controller still holds too many. */
void report_send(void);

#endif
