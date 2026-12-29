#ifndef SI_GAMEPAD_BT_CONNECT_H
#define SI_GAMEPAD_BT_CONNECT_H

/* Page the peer of the current mode, or restart the whole sequence. */
unsigned bluetooth_connect(void);
void host_restart(void);

#endif
