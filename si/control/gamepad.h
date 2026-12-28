#ifndef SI_CONTROL_GAMEPAD_H
#define SI_CONTROL_GAMEPAD_H

/* One pass of the gamepad: the sample of Main, the report for the host and
 * the output of the host. */
void gamepad_service(void);
void hid_process(void);

#endif
