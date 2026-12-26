#ifndef SI_ROUTER_H
#define SI_ROUTER_H

#include <stdint.h>

typedef uint16_t RecordKey;
enum {
    RECORD_USER_FIRST = 1,
    RECORD_USB_MIC_GAIN = 6,
    RECORD_MODEL = 21,
    RECORD_USER_LAST = 49,
    RECORD_VM_FIRST = 50,
    RECORD_RADIO_TRIM = 93,
    RECORD_VM_LAST = 99,
    RECORD_BT_NAME = 101,
    RECORD_ADDRESS = 102,
    RECORD_LE_PEERS = 104,
    RECORD_OSCILLATOR = 110,
    RECORD_LAST_PEER = 116,
    RECORD_INPUT_OPTIONS = 117,
    RECORD_STICK_CALIBRATION = 118,
    RECORD_CLASSIC_PEERS = 119,
    RECORD_PROFILE = 120,
    RECORD_NEXT_MODE = 121,
    RECORD_SWITCH_FACTORY = 122,
    RECORD_SETTINGS = 123,
    RECORD_SWITCH_COLORS = 125,
    RECORD_FLASHPLAY = 126,
    RECORD_FILE_FIRST = 512,
    RECORD_RF_POWER = 601,
    RECORD_TWS_CODE = 602,
    RECORD_AEC = 604,
    RECORD_LRC = 607,
    RECORD_FILE_LAST = 700
};

int records_start(void);
int records_read(RecordKey key, void *data, uint16_t size);
int records_write(RecordKey key, const void *data, uint16_t size);

#endif
