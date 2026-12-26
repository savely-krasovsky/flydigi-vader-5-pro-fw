#ifndef SI_ROUTER_H
#define SI_ROUTER_H

#include <stdint.h>

typedef uint16_t RecordKey;
enum {
    RECORD_MODEL = 21,
    RECORD_RADIO_TRIM = 93,
    RECORD_BT_NAME = 101,
    RECORD_ADDRESS = 102,
    RECORD_OSCILLATOR = 110,
    RECORD_NEXT_MODE = 121,
    RECORD_SWITCH_FACTORY = 122,
    RECORD_SETTINGS = 123,
    RECORD_SWITCH_COLORS = 125,
    RECORD_FILE_FIRST = 512,
    RECORD_FILE_LAST = 700
};

int records_start(void);
int records_read(RecordKey key, void *data, unsigned size);
int records_write(RecordKey key, const void *data, unsigned size);

#endif
