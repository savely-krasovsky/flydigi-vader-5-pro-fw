#ifndef SI_GAMEPAD_SERVICE_H
#define SI_GAMEPAD_SERVICE_H

/* One pass of the gamepad: the sample of Main, the report for the host and
 * the output of the host. */
void gamepad_service(void);
void hid_process(void);

#endif
