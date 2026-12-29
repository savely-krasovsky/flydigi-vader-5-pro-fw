#ifndef SI_GAMEPAD_BT_LINK_H
#define SI_GAMEPAD_BT_LINK_H

#include "apps/gamepad/include/bluetooth_events.h"
#include <stdbool.h>

/* Post an event to the Bluetooth application. */
void link_post(BluetoothEvent event);
/* Ask for a connection that the host starts, or that this side starts. */
void link_request(bool pair);
void link_queue_power_off(void);

/* Count the time Home is held. True once it is long enough for pairing. */
bool link_pairing_held(void);

/* Restart the host to wait for a new peer, or to call the saved one. */
void link_pair(void);
void link_reconnect(void);

#endif
