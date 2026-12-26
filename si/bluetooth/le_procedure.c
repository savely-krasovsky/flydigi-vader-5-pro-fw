#include "bluetooth/le_procedure.h"
#include "bluetooth/bytes.h"
#include "bluetooth/le_callbacks.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_disconnect.h"
#include "bluetooth/le_meta.h"
#include "bluetooth/le_service.h"
#include "bluetooth/le_watchdog.h"
#include "bluetooth/le_window.h"
#include "bluetooth/transport.h"
#include "system/fault.h"

enum { PROCEDURE_SLOTS = 5, RESPONSE_MS = 40000 };
enum { REMOTE_VERSION = 12, LOCAL_TERMINATION = 0x16, RESPONSE_TIMEOUT = 0x22 };
static const char remote_version_fields[] = "1H122";

_Static_assert(sizeof(LeProcedure) == 8 && offsetof(LeProcedure, step) == 4 &&
                   offsetof(LeLink, read) == 104 && offsetof(LeLink, write) == 105 &&
                   offsetof(LeLink, instant) == 114,
               "LE procedure queue");

static unsigned local_error(LeResult result)
{
    if (result == LE_SUCCESS)
        return 0;
    if (result == LE_RESPONSE_TIMEOUT)
        return RESPONSE_TIMEOUT;
    cpu_assert_debug();
    for (;;) {
    }
}

void le_finish_procedure(LeLink *link, const struct LeReceive *packet, LeResult result)
{
    LeProcedure *procedure = &link->procedures[link->read];
    uint8_t step = procedure->step;
    uint16_t action = procedure->actions[step];
    if ((uint8_t)action != LL_END) {
        /* An early response or timeout skips the rest of the exchange. */
        do {
            action = procedure->actions[++step];
        } while ((uint8_t)action != LL_END);
        le_control(link->slot, LE_BLOCK_DATA, 0u);
        le_control(link->slot, LE_BLOCK_CONTROL, 0u);
    }

    switch (action >> 8) {
        case COMPLETE_UPDATE:
        case COMPLETE_PARAMETERS:
            le_update_complete(link, packet, result);
            break;
        case APPLY_PARAMETERS:
            le_control(link->slot, LE_SET_INSTANT, (unsigned)link->instant);
            le_at_event(link, le_apply_update, link->instant - 1u);
            le_after_event(link, le_update_success, link->instant);
            break;
        case APPLY_CHANNELS:
            le_control(link->slot, LE_SET_INSTANT, (unsigned)link->instant);
            le_at_event(link, le_apply_channels, link->instant - 1u);
            break;
        case COMPLETE_FEATURES:
        case COMPLETE_PERIPHERAL_FEATURES:
            le_features_complete(link, packet, result);
            break;
        case COMPLETE_VERSION: {
            const uint8_t *version = packet->payload + 1;
            hci_event(REMOTE_VERSION, remote_version_fields, local_error(result), link->handle,
                      version[0], bt_read16(version, 1), bt_read16(version, 3));
            break;
        }
        case COMPLETE_START:
        case COMPLETE_KEY_REPLY:
            le_control(link->slot, LE_BLOCK_DATA, 0u);
            le_encryption_change(link, packet, result);
            break;
        case COMPLETE_REFRESH:
        case COMPLETE_REFRESH_REPLY:
            le_control(link->slot, LE_BLOCK_DATA, 0u);
            le_refresh_complete(link, packet, result);
            break;
        case COMPLETE_TERMINATE:
            le_disconnected(link, local_error(result) ? RESPONSE_TIMEOUT : LOCAL_TERMINATION);
            break;
    }
    procedure->actions = NULL;
    link->read = link->read == PROCEDURE_SLOTS - 1 ? 0 : link->read + 1;
}

void le_response_expired(void *context)
{
    LeLink *link = context;
    if (link) {
        le_cancel_response(link);
        le_finish_procedure(link, NULL, LE_RESPONSE_TIMEOUT);
        le_disconnected(link, RESPONSE_TIMEOUT);
    }
}

void le_control_action(unsigned action, LeLink *link, const struct LeReceive *packet)
{
    LeProcedure *procedure = &link->procedures[link->read];
    if (!procedure->actions)
        return;

    LeResult result = LE_SUCCESS;
    if (action == (LL_RECEIVE | LL_REJECT_IND)) {
        result = LE_REJECT;
    } else {
        if (action == (LL_RECEIVE | LL_UNKNOWN_RSP) || action == (LL_RECEIVE | LL_REJECT_EXT_IND)) {
            /* Both replies name the command they rejected. The controller
             * backs up to that command before comparing its opcode. */
            --procedure->step;
            if (packet->payload[1] == (uint8_t)procedure->actions[procedure->step])
                result = action == (LL_RECEIVE | LL_UNKNOWN_RSP) ? LE_UNKNOWN_RESPONSE
                                                                 : LE_REJECT_EXTENDED;
        }
        if (result == LE_SUCCESS) {
            if (procedure->actions[procedure->step] != action)
                return;
            ++procedure->step;
            if ((uint8_t)procedure->actions[procedure->step] != LL_END)
                return;
        }
    }
    le_cancel_response(link);
    le_finish_procedure(link, packet, result);
}

void le_start_response_timer(LeLink *link)
{
    link->response_timer = le_timer_start(RESPONSE_MS, le_response_expired);
    if (!link->response_timer) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    le_timer_bind(link->response_timer, link);
}
