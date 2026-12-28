#ifndef SI_CONTROL_BLUETOOTH_LINK_H
#define SI_CONTROL_BLUETOOTH_LINK_H

#include "system/bluetooth_events.h"
#include <stdbool.h>

/* TaskState.indicator_period */
enum { PAIR_INTERVAL = 8, CONNECT_INTERVAL = 25 };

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
