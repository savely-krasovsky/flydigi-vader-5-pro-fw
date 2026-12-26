#ifndef SI_LE_PROCEDURE_H
#define SI_LE_PROCEDURE_H

#include "bluetooth/le_event.h"

typedef enum {
    LL_CONNECTION_UPDATE_IND,
    LL_CHANNEL_MAP_IND,
    LL_TERMINATE_IND,
    LL_ENC_REQ,
    LL_ENC_RSP,
    LL_START_ENC_REQ,
    LL_START_ENC_RSP,
    LL_UNKNOWN_RSP,
    LL_FEATURE_REQ,
    LL_FEATURE_RSP,
    LL_PAUSE_ENC_REQ,
    LL_PAUSE_ENC_RSP,
    LL_VERSION_IND,
    LL_REJECT_IND,
    LL_PERIPHERAL_FEATURE_REQ,
    LL_CONNECTION_PARAM_REQ,
    LL_CONNECTION_PARAM_RSP,
    LL_REJECT_EXT_IND,
    LL_PING_REQ,
    LL_PING_RSP,
    LL_LENGTH_REQ,
    LL_LENGTH_RSP,
    LL_PHY_REQ,
    LL_PHY_RSP,
    LL_PHY_UPDATE_IND,
    LL_CALIBRATION_REQ = 0x40,
    LL_CALIBRATION_RSP,
    LL_VENDOR_STATUS,
    LL_VENDOR_CONTROL = 0x44,
    LL_VENDOR_READY,
    LL_VENDOR_REQUEST = 0x48,
    LL_OFFSET_IND,
    LL_OFFSET_ACK = 0x50
} LeOpcode;

/* A procedure alternates control PDUs with peer responses or a local
 * transmit acknowledgement. The last word selects its completion event. */
enum { LL_RECEIVE = 0x4000, LL_SENT = 0x8000, LL_END = 0xff };

typedef enum {
    COMPLETE_UPDATE,
    COMPLETE_PARAMETERS,
    APPLY_PARAMETERS,
    APPLY_CHANNELS = 5,
    COMPLETE_FEATURES,
    COMPLETE_PERIPHERAL_FEATURES,
    COMPLETE_VERSION,
    COMPLETE_START,
    COMPLETE_REFRESH,
    COMPLETE_KEY_REPLY,
    COMPLETE_REFRESH_REPLY,
    COMPLETE_TERMINATE = 14,
    COMPLETE_LENGTH
} LeCompletion;

void le_finish_procedure(LeLink *link, const struct LeReceive *packet, LeResult result);
void le_control_action(unsigned action, LeLink *link, const struct LeReceive *packet);
void le_response_expired(void *context);
void le_start_response_timer(LeLink *link);

#endif
