#ifndef SI_GAMEPAD_BT_CONNECT_H
#define SI_GAMEPAD_BT_CONNECT_H

/* The octets of a link key that stands for a peer without one. */
enum { NO_LINK_KEY = 1 };

/* Page the peer of the current mode, or restart the whole sequence. */
unsigned bluetooth_connect(void);
void host_restart(void);
void bluetooth_release_usb(void);

#endif
