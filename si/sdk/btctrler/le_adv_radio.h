#ifndef SI_LE_ADV_RADIO_H
#define SI_LE_ADV_RADIO_H

#include "sdk/btctrler/le_radio.h"

typedef enum {
    ADV_IND,
    ADV_DIRECT_IND,
    ADV_NONCONN_IND,
    SCAN_REQ,
    SCAN_RSP,
    CONNECT_IND,
    ADV_SCAN_IND,
} LeAdvType;

/* The interval between two events and the spacing within one are in slots. */
typedef struct {
    uint16_t interval, spacing;
    uint8_t count, channels, filter, type;
} LeAdvSchedule;

_Static_assert(sizeof(LeAdvSchedule) == 8 && offsetof(LeAdvSchedule, type) == 7,
               "LE advertising schedule");

void le_adv_packet(const LeRadio *radio, LePacket *packet, uint8_t type, uint8_t length,
                   const uint8_t *data);
int le_adv_start(LeSlot *slot, const LeAdvSchedule *schedule);

#endif
