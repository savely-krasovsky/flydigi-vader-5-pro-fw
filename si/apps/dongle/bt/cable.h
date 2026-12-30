#ifndef SI_GAMEPAD_BT_CABLE_H
#define SI_GAMEPAD_BT_CABLE_H

/* One tick while the cable has the pad. */
void cable_tick(void);

/* Leave the radio link when a host has configured the USB port. */
void cable_check(void);

#endif
