#ifndef SI_GAMEPAD_RECORDS_H
#define SI_GAMEPAD_RECORDS_H

#include "system/syscfg_id.h"

/* Keys in the gamepad's existing VM and configuration files. */
enum {
    RECORD_USB_MIC_GAIN = 6,
    RECORD_MODEL = 21,
    /* Soundbox 0.0.6 uses 93 for DAC trim and 94 for Bluetooth. */
    RECORD_RADIO_TRIM = 93,
    RECORD_LE_PEERS = 104,
    RECORD_LAST_PEER = 116,
    RECORD_INPUT_OPTIONS = 117,
    RECORD_STICK_CALIBRATION = 118,
    RECORD_CLASSIC_PEERS = 119,
    RECORD_PROFILE = 120,
    RECORD_NEXT_MODE = 121,
    RECORD_SWITCH_FACTORY = 122,
    RECORD_SETTINGS = 123,
    RECORD_SWITCH_COLORS = 125,
    RECORD_FLASHPLAY = 126
};

#endif
