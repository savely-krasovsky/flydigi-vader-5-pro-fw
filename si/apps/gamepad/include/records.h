#ifndef SI_GAMEPAD_RECORDS_H
#define SI_GAMEPAD_RECORDS_H

#include "storage/router.h"

/* Keys in the gamepad's existing VM and configuration files. */
enum {
    RECORD_MODEL = 21,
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
