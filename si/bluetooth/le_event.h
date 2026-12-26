#ifndef SI_LE_EVENT_H
#define SI_LE_EVENT_H

#include "bluetooth/le_link.h"

typedef enum {
    LE_SUCCESS,
    LE_REJECT,
    LE_REJECT_EXTENDED,
    LE_UNKNOWN_RESPONSE,
    LE_RESPONSE_TIMEOUT
} LeResult;

int le_meta_event(int subevent, const char *format, ...);
void le_update_complete(LeLink *link, const struct LeReceive *packet, LeResult result);
void le_update_success(LeLink *link);
void le_features_complete(LeLink *link, const struct LeReceive *packet, LeResult result);
void le_encryption_change(LeLink *link, const struct LeReceive *packet, LeResult result);
void le_refresh_complete(LeLink *link, const struct LeReceive *packet, LeResult result);
void le_disconnect_complete(unsigned handle, uint8_t reason);
void le_disconnected(LeLink *link, uint8_t reason);
void le_connection_failed(LeLink *link);
void le_connection_complete(LeLink *link, uint8_t status);

#endif
