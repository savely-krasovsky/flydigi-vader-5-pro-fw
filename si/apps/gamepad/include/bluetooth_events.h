#ifndef SI_LINK_BLUETOOTH_H
#define SI_LINK_BLUETOOTH_H

extern const char bt_main_name[];

typedef enum {
    BT_START = 0x400001,
    BT_CABLE = 0x400002,
    BT_MODE_CHANGE = 0x400003,
    BT_PAIR = 0x400004,
    BT_CONNECT = 0x400007,
    BT_CLASSIC = 0x400008,
    BT_POWER_OFF = 0x40000a,
    BT_FLASHPLAY = 0x40000e,
    BT_LE_CONNECTED = 0x40000f
} BluetoothEvent;

enum { IDLE_MODE = 2, RECONNECT_MODE = 4, WAKE_MODE = 7 };

#endif
