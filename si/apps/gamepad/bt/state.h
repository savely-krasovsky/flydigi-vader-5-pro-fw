#ifndef SI_GAMEPAD_BT_STATE_H
#define SI_GAMEPAD_BT_STATE_H

#include <stdint.h>

/* What the parts of the Bluetooth application keep. */
typedef struct {
    uint8_t restored_action;
    uint8_t switch_divider;
} BluetoothWork;

extern BluetoothWork bluetooth_work;

#endif
